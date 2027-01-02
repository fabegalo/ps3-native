/* Diagnostic builds only. PS3_NATIVE_JOB_CAPTURE names an unused local file that
 * receives real SPU calls with everything they read and write. Optional:
 *   PS3_NATIVE_JOB_PC     "list", or the only indirect call target to take (0x...)
 *   PS3_NATIVE_JOB_COUNT  calls to keep (1)
 *   PS3_NATIVE_JOB_EVERY  record one of every N calls of each SPU thread (1)
 *   PS3_NATIVE_JOB_STEP   keep a recorded call each time this many microseconds of them
 *                         have run, so that every kept call stands for the same time (0: all)
 *   PS3_NATIVE_JOB_AFTER  seconds after the first SPU call to start keeping (0)
 * Run a module of the same AOT inventory and ABI with --replay-spu FILE under a
 * timeout; PS3_NATIVE_JOB_REPEAT replays the whole file that many times and the
 * times printed then compare two modules. Only use trusted local captures: they
 * contain guest data. Replay supplies external observations, including
 * conditional-store outcomes. It validates and times AOT code, not the
 * scheduling of the original race. */
static void live_wrch(spu_context*, uint32_t, u128);
static u128 live_rdch(spu_context*, uint32_t);
static uint32_t live_rchcnt(spu_context*, uint32_t);

enum { JOB_LIMIT = 16 << 20 };
#define JOB_PATIENCE_NS 200000000ull
typedef struct {
    spu_context *ctx;
    unsigned char *data;    /* NULL: a call only followed to its return */
    size_t offset, size;
    int replay;
    uint32_t depth, ret, pc;
    int image;
    uint64_t start;
} job_tape;
static SPU_TLS job_tape job;
static atomic_uint job_kept;
static _Atomic uint64_t job_recorded;       /* time in recorded calls */
static _Atomic uint64_t job_from, job_time; /* when capture began; time in the calls it followed since */
static _Atomic uint64_t job_passed[64];     /* targets that never come back in time */
static int job_mode = -1;
int ps3_job_recording(void)
{
    if (job_mode < 0) {
        const char *path = getenv("PS3_NATIVE_JOB_CAPTURE");
        job_mode = path && *path;
    }
    return job_mode;
}

static uint64_t job_number(const char *name, uint64_t otherwise)
{
    const char *text = getenv(name);
    return text && *text ? strtoull(text, NULL, 0) : otherwise;
}

static void job_drop(void)
{
    if (!job.replay) free(job.data);
    job = (job_tape){0};
}

static void job_pass(int image, uint32_t pc)
{
    const uint64_t key = (uint64_t)(uint32_t)image << 32 | pc | 1;
    for (unsigned i = 0; i < 64; ++i) {
        uint64_t empty = 0;
        if (atomic_compare_exchange_strong(&job_passed[i], &empty, key)) {
            fprintf(stderr, "[spu-job] left out entry=%05x image=%d\n", pc, image);
            return;
        }
        if (empty == key) return;
    }
}

static int job_is_passed(int image, uint32_t pc)
{
    const uint64_t key = (uint64_t)(uint32_t)image << 32 | pc | 1;
    for (unsigned i = 0; i < 64; ++i) {
        const uint64_t at = atomic_load_explicit(&job_passed[i], memory_order_relaxed);
        if (at == key) return 1;
        if (!at) break;
    }
    return 0;
}

static void job_error(const char *why)
{
    fprintf(stderr, "[spu-job] %s at byte %zu\n", why, job.offset);
    if (job.replay) exit(1);
    job_pass(job.image, job.pc);
    job_drop();
}

static void job_bytes(void *data, size_t n, int input, const char *field)
{
    if (!job.data) return;
    if (!job.replay) {
        if (n > JOB_LIMIT - job.offset) { job_error("capture limit"); return; }
        if (n > job.size - job.offset) {
            size_t size = job.size;
            while (n > size - job.offset) size *= 2;
            unsigned char *grown = realloc(job.data, size);
            if (!grown) { job_error("out of memory"); return; }
            job.data = grown; job.size = size;
        }
        memcpy(job.data + job.offset, data, n);
    } else {
        unsigned char *tape = job.data + job.offset;
        if (n > job.size - job.offset) job_error(input ? "short input" : "short result");
        if (input) memcpy(data, tape, n);
        else if (memcmp(tape, data, n)) {
            size_t j = 0;
            while (tape[j] == ((unsigned char*)data)[j]) ++j;
            job.offset += j;
            fprintf(stderr, "[spu-job] %s+%zu expected %02x got %02x\n",
                field, j, tape[j], ((unsigned char*)data)[j]);
            job_error("mismatch");
        }
    }
    job.offset += n;
}

static void job_state(spu_context *c, int input)
{
    /* Never serialize host pointers, TLS, locks, caches or callbacks. */
#define FIELD(x) job_bytes(&c->x, sizeof c->x, input, #x)
    FIELD(pc);
    /* What either side left out as dead (regs_lost) is not a result. */
    uint64_t lost = input ? 0 : c->regs_lost;
    job_bytes(&lost, sizeof lost, 1, "lost registers");
    lost |= c->regs_lost;
    for (unsigned r = 0; r < 128; ++r) {
        u128 left;
        if (!input && job.replay && r - 16 < 64 && (lost >> (r - 16) & 1)) job_bytes(&left, sizeof left, 1, "gpr");
        else FIELD(gpr[r]);
    }
    FIELD(status); FIELD(stop_code);
    FIELD(spu_id); FIELD(spu_group_id); FIELD(image_id);
    FIELD(srr0); FIELD(int_enable); FIELD(event_status); FIELD(event_mask);
    FIELD(mfc_lsa); FIELD(mfc_eah); FIELD(mfc_eal); FIELD(mfc_size);
    FIELD(mfc_tag); FIELD(mfc_tag_status); FIELD(mfc_tag_mask);
    FIELD(atomic_stat); FIELD(resv_valid); FIELD(resv_ea); FIELD(resv_line);
    FIELD(resident_ovl); FIELD(resident_task); FIELD(resident_code);
    FIELD(initial_code_index); FIELD(reloc_delta); FIELD(host_depth); FIELD(drain_ret_pc);
#undef FIELD
    job_bytes(c->ls, SPU_LS_SIZE, input, "LS");
}

static void job_open(spu_context *c)
{
    char magic[] = "PS3JOB2";
    job_bytes(magic, sizeof magic, 0, "format");
    job_state(c, 1);
}

static void job_begin(spu_context *c)
{
    if (job.ctx) {
        if (job.ctx != c || job.replay) return;
        /* A halt or stack reset leaves without returning. */
        if (c->host_depth < job.depth || (c->host_depth == job.depth && c->drain_ret_pc != job.ret)) job_drop();
        else if (ps3_ft_now() - job.start > JOB_PATIENCE_NS) { job_pass(job.image, job.pc); job_drop(); }
        else return;
    }
    if (c->execution_domain || !c->drain_ret_pc ||
        c->drain_ret_pc != c->gpr[0]._u32[0] || c->list_stall_mask || c->irq_saved) return;
    if (!ps3_job_recording()) return;
    const char *pc = getenv("PS3_NATIVE_JOB_PC");
    if (pc && !strcmp(pc, "list")) {
        static SPU_TLS uint8_t seen[SPU_LS_SIZE / 4];
        static SPU_TLS unsigned count;
        if (count < 48 && !seen[c->pc >> 2]) {
            seen[c->pc >> 2] = 1;
            ++count;
            fprintf(stderr, "[spu-call] pc=%05x return=%05x depth=%u image=%d\n",
                c->pc, c->drain_ret_pc, c->host_depth, c->image_id);
        }
        return;
    }
    if (pc) {
        char *end;
        unsigned long target = strtoul(pc, &end, 0);
        if (end == pc || *end || c->pc != target) return;
    }
    if (job_is_passed(c->image_id, c->pc)) return;
    static _Atomic uint64_t first;
    const uint64_t now = ps3_ft_now();
    uint64_t from = 0;
    if (atomic_compare_exchange_strong(&first, &from, now)) from = now;
    job = (job_tape){.ctx = c, .depth = c->host_depth, .ret = c->drain_ret_pc, .pc = c->pc,
                     .image = c->image_id, .start = now};
    static SPU_TLS uint64_t calls;
    if (now - from < job_number("PS3_NATIVE_JOB_AFTER", 0) * 1000000000ull ||
        atomic_load(&job_kept) >= job_number("PS3_NATIVE_JOB_COUNT", 1)) return;
    from = 0;
    atomic_compare_exchange_strong(&job_from, &from, now);
    const uint64_t every = job_number("PS3_NATIVE_JOB_EVERY", 1);
    if (every > 1 && ++calls % every) return;
    job.size = 1 << 20;
    job.data = malloc(job.size);
    if (job.data) { job_open(c); job.start = ps3_ft_now(); }
}

static void job_keep(void)
{
    static _Atomic int busy;
    if (atomic_exchange(&busy, 1)) return;      /* another thread is writing: this sample is not needed */
    const unsigned limit = (unsigned)job_number("PS3_NATIVE_JOB_COUNT", 1), n = atomic_load(&job_kept);
    if (n < limit) {
        FILE *f = fopen(getenv("PS3_NATIVE_JOB_CAPTURE"), n ? "ab" : "wbx");
        if (!f || fwrite(job.data, 1, job.offset, f) != job.offset || fclose(f)) {
            perror("SPU capture");
            atomic_store(&job_kept, UINT32_MAX);
        } else {
            atomic_store(&job_kept, n + 1);
            fprintf(stderr, "[spu-job] captured %u entry=%05x image=%d %zu bytes\n", n, job.pc, job.image, job.offset);
            if (n + 1 == limit) fprintf(stderr, "[spu-job] followed calls took %.1f ms in %.1f ms\n",
                atomic_load(&job_time) / 1e6, (ps3_ft_now() - atomic_load(&job_from)) / 1e6);
        }
    }
    atomic_store(&busy, 0);
}

void ps3_job_return(spu_context *c)
{
    if (job.ctx != c || job.replay || job.depth != c->host_depth || job.ret != c->pc) return;
    if (job.data) {
        const uint64_t step = job_number("PS3_NATIVE_JOB_STEP", 0) * 1000, spent = ps3_ft_now() - job.start;
        const uint64_t before = atomic_fetch_add(&job_recorded, spent);
        if (!step || before / step != (before + spent) / step) {
            uint32_t end = 0xffffffff;
            job_bytes(&end, sizeof end, 0, "return");
            job_state(c, 0);
            uint64_t lived = spent;
            job_bytes(&lived, sizeof lived, 1, "time");
            if (job.data) job_keep();
        }
    } else if (atomic_load_explicit(&job_from, memory_order_relaxed))
        atomic_fetch_add(&job_time, ps3_ft_now() - job.start);
    job_drop();
}

static int job_sooner(const void *a, const void *b)
{
    const uint64_t x = *(const uint64_t*)a, y = *(const uint64_t*)b;
    return (x > y) - (x < y);
}

int ps3_job_replay(const char *path)
{
    static spu_context c;
    enum { CALLS = 4096 };
    static struct { uint32_t pc; int image; uint64_t lived; } call[CALLS];
    FILE *f = fopen(path, "rb");
    long size;
    if (!f) { perror("SPU replay"); return 2; }
    if (fseek(f, 0, SEEK_END) || (size = ftell(f)) < 2L * SPU_LS_SIZE || size > (1L << 30) || fseek(f, 0, SEEK_SET)) {
        fclose(f);
        return 2;
    }
    unsigned char *tape = malloc((size_t)size);
    const int complete = tape && fread(tape, 1, (size_t)size, f) == (size_t)size;
    fclose(f);
    if (!complete) return 2;
    const uint64_t passes = job_number("PS3_NATIVE_JOB_REPEAT", 1);
    uint64_t *spent = passes && passes <= 10000 ? malloc((size_t)passes * CALLS * sizeof *spent) : NULL;
    if (!spent) return 2;
    unsigned calls = 0;
    job_mode = 0;   /* as a normal module runs */
    for (uint64_t pass = 0; pass < passes; ++pass) {
        size_t at = 0;
        for (calls = 0; at < (size_t)size; ++calls) {
            if (calls == CALLS) return 2;
            spu_context_init(&c, 0);
            job = (job_tape){.ctx = &c, .data = tape + at, .size = (size_t)size - at, .replay = 1};
            job_open(&c);
            job.ret = c.drain_ret_pc;
            if (!job.ret || job.ret >= SPU_LS_SIZE || c.pc >= SPU_LS_SIZE ||
                ((job.ret | c.pc) & 3) || job.ret != c.gpr[0]._u32[0]) job_error("invalid call");
            const uint32_t pc = c.pc, depth = c.host_depth;
            const int image = c.image_id;
            c.steps = 1;
            if (g_spu_direct < 0) spu_direct_init();
            spu_depth_guard_check(&c);
            const uint64_t mode = spu_float_mode_enter(), start = ps3_ft_now();
            spu_indirect_branch(&c);
            spu_drain_call(&c, job.ret);
            spent[calls * passes + pass] = ps3_ft_now() - start;
            spu_float_mode_leave(mode);
            if (c.pc != job.ret || c.host_depth != depth) job_error("missing return");
            uint32_t end = 0xffffffff;
            job_bytes(&end, sizeof end, 0, "return");
            job_state(&c, 0);
            job_bytes(&call[calls].lived, sizeof call[calls].lived, 1, "time");
            at += job.offset;
            call[calls].pc = pc; call[calls].image = image;
        }
    }
    for (unsigned i = 0; i < calls; ++i) {
        uint64_t *const times = spent + i * passes;
        qsort(times, (size_t)passes, sizeof *times, job_sooner);
        printf("[spu-job] matched %u entry=%05x image=%d live=%llu best=%llu median=%llu ns\n", i, call[i].pc, call[i].image,
            (unsigned long long)call[i].lived, (unsigned long long)times[0], (unsigned long long)times[passes / 2]);
    }
    free(spent);
    free(tape);
    return 0;
}

static void job_dma(spu_context *c, uint32_t ls, uint64_t ea, uint32_t n, uint32_t op, int get)
{
    if (ls > SPU_LS_SIZE || n > SPU_LS_SIZE-ls) { job_error("DMA bounds"); return; }
    uint32_t meta[] = {op, ls, (uint32_t)(ea >> 32), (uint32_t)ea, n, c->mfc_tag};
    job_bytes(meta, sizeof meta, 0, "DMA");
    job_bytes(c->ls+ls, n, get, get ? "GET" : "PUT");
}

static int mfc_do_transfer(spu_context *c, uint32_t ls, uint64_t ea, uint32_t n, uint32_t op)
{
    int rc = job.replay ? 0 : mfc_live_transfer(c, ls, ea, n, op);
    if (job.ctx == c && job.data) {
        if (rc || (!mfc_is_get(op) && !mfc_is_put(op))) job_error("unsupported DMA");
        else {
            job_dma(c, ls, ea, n, op, mfc_is_get(op));
            if (job.replay && mfc_is_get(op)) {
                extern void spu_overlay_note_get(spu_context*, uint32_t, const uint8_t*, uint32_t);
                spu_code_write_check(c, ls, n);
                spu_overlay_note_get(c, (uint32_t)ea, c->ls+ls, n);
            }
        }
    }
    return rc;
}

static void job_channel(uint32_t kind, uint32_t channel, uint32_t *v)
{
    uint32_t header[] = {kind, channel};
    job_bytes(header, sizeof header, 0, "channel");
    job_bytes(v, sizeof *v, kind != 1, "channel value");
}

void spu_wrch(spu_context *c, uint32_t ch, u128 value)
{
    if (job.ctx != c || !job.data) { live_wrch(c, ch, value); return; }
    uint32_t v = value._u32[0];
    job_channel(1, ch, &v);
    if (!job.replay) live_wrch(c, ch, value);
    if (!job.data) return;
    if (ch == MFC_Cmd) {
        uint64_t ea = ((uint64_t)c->mfc_eah << 32) | c->mfc_eal;
        if (v == MFC_GETLLAR_CMD || v == MFC_PUTLLC_CMD ||
            v == MFC_PUTLLUC_CMD || v == MFC_PUTQLLUC_CMD) {
            job_dma(c, c->mfc_lsa & SPU_LS_MASK & ~127u, ea & ~127ull, 128, v, v == MFC_GETLLAR_CMD);
            job_bytes(&c->atomic_stat, 4, 1, "atomic status");
            job_bytes(&c->resv_valid, sizeof c->resv_valid, 1, "reservation");
            job_bytes(&c->resv_ea, 4, 1, "line");
            job_bytes(c->resv_line, 128, 1, "snapshot");
        } else if (job.replay && v != MFC_BARRIER_CMD && v != MFC_EIEIO_CMD && v != MFC_SYNC_CMD) {
            if (mfc_is_list(v)) {
                if (c->mfc_size > 16384 || (c->mfc_size & 7)) job_error("invalid list");
                mfc_do_list_transfer(c, c->mfc_eal & SPU_LS_MASK, ea & ~0xffffffffull, c->mfc_size, v);
            } else mfc_do_transfer(c, c->mfc_lsa, ea, c->mfc_size, v);
        }
    } else if (job.replay) {
        switch (ch) {
        case SPU_WrEventMask: case SPU_WrEventAck: case SPU_WrSRR0:
        case MFC_WrListStallAck: case MFC_LSA: case MFC_EAH: case MFC_EAL: case MFC_Size: case MFC_TagID: case MFC_WrTagMask:
            live_wrch(c, ch, value); break;
        }
    }
    job_bytes(&c->event_status, 4, 1, "events");
    job_bytes(&c->event_mask, 4, 0, "mask");
    job_bytes(&c->mfc_tag_status, 4, 1, "tags");
}

u128 spu_rdch(spu_context *c, uint32_t ch)
{
    if (job.ctx != c || !job.data) return live_rdch(c, ch);
    uint32_t v = job.replay ? 0 : live_rdch(c, ch)._u32[0];
    job_channel(2, ch, &v);
    if (job.replay && ch == MFC_RdListStallStat) c->list_stall_stat = c->list_stall_sn_acked = 0;
    job_bytes(&c->event_status, 4, 1, "events");
    job_bytes(&c->mfc_tag_status, 4, 1, "tags");
    return spu_make_preferred_u32(v);
}

uint32_t spu_rchcnt(spu_context *c, uint32_t ch)
{
    if (job.ctx != c || !job.data) return live_rchcnt(c, ch);
    uint32_t v = job.replay ? 0 : live_rchcnt(c, ch);
    job_channel(3, ch, &v);
    return v;
}
