/* Diagnostic builds only. Set PS3_NATIVE_JOB_CAPTURE to an unused local file
 * and PS3_NATIVE_JOB_PC to "list" or an observed indirect call target (0x...).
 * Run the same module with --replay-spu FILE under a timeout. Only use trusted
 * local captures from the same AOT inventory and ABI. These contain guest data.
 * Replay supplies external observations, including conditional-store outcomes.
 * It validates AOT code, not the scheduling of the original race. */
static void live_wrch(spu_context*, uint32_t, u128);
static u128 live_rdch(spu_context*, uint32_t);
static uint32_t live_rchcnt(spu_context*, uint32_t);

typedef struct {
    spu_context *ctx;
    FILE *file;
    size_t offset;
    int replay;
    uint32_t depth, ret;
} job_tape;
static SPU_TLS job_tape job;
static atomic_flag job_claimed = ATOMIC_FLAG_INIT;

static void job_error(const char *why)
{
    fprintf(stderr, "[spu-job] %s at byte %zu\n", why, job.offset);
    if (job.replay) exit(1);
    if (job.file) fclose(job.file);
    job = (job_tape){0};
}

static void job_bytes(void *data, size_t n, int input, const char *field)
{
    if (!job.file) return;
    if (n > (16u << 20) - job.offset) { job_error("capture limit"); return; }
    if (!job.replay) {
        if (fwrite(data, 1, n, job.file) != n) { job_error("write failed"); return; }
    } else if (input) {
        if (fread(data, 1, n, job.file) != n) job_error("short input");
    } else {
        unsigned char buf[4096];
        for (size_t i = 0; i < n;) {
            size_t size = n-i < sizeof buf ? n-i : sizeof buf;
            if (fread(buf, 1, size, job.file) != size) job_error("short result");
            if (memcmp(buf, (unsigned char*)data+i, size)) {
                size_t j = 0;
                while (buf[j] == ((unsigned char*)data)[i+j]) ++j;
                job.offset += i+j;
                fprintf(stderr, "[spu-job] %s+%zu expected %02x got %02x\n",
                    field, i+j, buf[j], ((unsigned char*)data)[i+j]);
                job_error("mismatch");
            }
            i += size;
        }
    }
    job.offset += n;
}

static void job_state(spu_context *c, int input)
{
    /* Never serialize host pointers, TLS, locks, caches or callbacks. */
#define FIELD(x) job_bytes(&c->x, sizeof c->x, input, #x)
    FIELD(pc); FIELD(gpr); FIELD(status); FIELD(stop_code);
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

static void job_start(spu_context *c, FILE *f, int replay)
{
    job = (job_tape){c, f, 0, replay};
    char magic[] = "PS3JOB1";
    job_bytes(magic, sizeof magic, 0, "format");
    job_state(c, 1);
    job.depth = c->host_depth;
    job.ret = c->drain_ret_pc;
}

static void job_begin(spu_context *c)
{
    if (job.file || c->execution_domain || !c->drain_ret_pc ||
        c->drain_ret_pc != c->gpr[0]._u32[0] || c->list_stall_mask || c->irq_saved) return;
    const char *path = getenv("PS3_NATIVE_JOB_CAPTURE");
    if (!path || !*path) return;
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
    if (atomic_flag_test_and_set(&job_claimed)) return;
    FILE *f = fopen(path, "wbx");
    if (!f) { perror("SPU capture"); return; }
    fprintf(stderr, "[spu-job] entry=%05x return=%05x image=%d\n", c->pc, c->drain_ret_pc, c->image_id);
    job_start(c, f, 0);
}

void ps3_job_return(spu_context *c)
{
    if (job.ctx != c || job.depth != c->host_depth || job.ret != c->pc) return;
    uint32_t end = 0xffffffff;
    job_bytes(&end, sizeof end, 0, "return");
    job_state(c, 0);
    if (!job.file) return;
    if (job.replay && (fgetc(job.file) != EOF || ferror(job.file))) job_error("trailing data");
    if (fclose(job.file)) { job.file = NULL; job_error("close failed"); return; }
    fprintf(stderr, "[spu-job] %s %zu bytes\n", job.replay ? "matched" : "captured", job.offset);
    job = (job_tape){0};
}

int ps3_job_replay(const char *path)
{
    static spu_context c;
    FILE *f = fopen(path, "rb");
    if (!f) { perror("SPU replay"); return 2; }
    if (fseek(f, 0, SEEK_END) || ftell(f) < 2L * SPU_LS_SIZE || ftell(f) > (16L << 20) ||
        fseek(f, 0, SEEK_SET)) {
        fclose(f);
        return 2;
    }
    spu_context_init(&c, 0);
    job_start(&c, f, 1);
    if (!job.ret || job.ret >= SPU_LS_SIZE || c.pc >= SPU_LS_SIZE ||
        ((job.ret | c.pc) & 3) || job.ret != c.gpr[0]._u32[0]) job_error("invalid call");
    uint64_t start = spu_host_ns();
    spu_indirect_branch(&c);
    spu_drain_call(&c, job.ret);
    if (job.file) job_error("missing return");
    fprintf(stderr, "[spu-job] replay including comparisons: %llu ns\n",
        (unsigned long long)(spu_host_ns()-start));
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
    if (job.ctx == c) {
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
    if (job.ctx != c) { live_wrch(c, ch, value); return; }
    uint32_t v = value._u32[0];
    job_channel(1, ch, &v);
    if (!job.replay) live_wrch(c, ch, value);
    if (!job.file) return;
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
        case MFC_LSA: case MFC_EAH: case MFC_EAL: case MFC_Size: case MFC_TagID: case MFC_WrTagMask:
            live_wrch(c, ch, value); break;
        }
    }
    if (c->list_stall_mask) { job_error("stalled list"); return; }
    job_bytes(&c->event_status, 4, 1, "events");
    job_bytes(&c->event_mask, 4, 0, "mask");
    job_bytes(&c->mfc_tag_status, 4, 1, "tags");
}

u128 spu_rdch(spu_context *c, uint32_t ch)
{
    if (job.ctx != c) return live_rdch(c, ch);
    uint32_t v = job.replay ? 0 : live_rdch(c, ch)._u32[0];
    job_channel(2, ch, &v);
    job_bytes(&c->event_status, 4, 1, "events");
    job_bytes(&c->mfc_tag_status, 4, 1, "tags");
    return spu_make_preferred_u32(v);
}

uint32_t spu_rchcnt(spu_context *c, uint32_t ch)
{
    if (job.ctx != c) return live_rchcnt(c, ch);
    uint32_t v = job.replay ? 0 : live_rchcnt(c, ch);
    job_channel(3, ch, &v);
    return v;
}
