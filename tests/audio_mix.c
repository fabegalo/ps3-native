/* Exercise the actual shared mixer without a device, thread or guest assets. */
#include "../external/ps3recomp/libs/audio/cellAudio.c"
uint8_t* vm_base;

#if AUDIO_BACKEND_WASAPI
/* Synthetic endpoint, not evidence of playback on a host audio device. */
static UINT32 mock_padding;
static HRESULT mock_padding_result, mock_get_result, mock_release_result, mock_stop_result;
static unsigned mock_get_calls, mock_release_calls, mock_stop_calls, mock_com_releases;
static float mock_output[256];
static HRESULT STDMETHODCALLTYPE mock_get_padding(IAudioClient* self, UINT32* padding)
{
    (void)self;
    if (SUCCEEDED(mock_padding_result)) *padding = mock_padding;
    return mock_padding_result;
}
static HRESULT STDMETHODCALLTYPE mock_get_buffer(IAudioRenderClient* self, UINT32 frames, BYTE** output)
{
    (void)self; ++mock_get_calls;
    if (frames != 128) return E_INVALIDARG;
    if (SUCCEEDED(mock_get_result)) *output = (BYTE*)mock_output;
    return mock_get_result;
}
static HRESULT STDMETHODCALLTYPE mock_release_buffer(IAudioRenderClient* self, UINT32 frames, DWORD flags)
{
    (void)self; ++mock_release_calls;
    if (frames != 128 || (flags && flags != AUDCLNT_BUFFERFLAGS_SILENT)) return E_INVALIDARG;
    if (SUCCEEDED(mock_release_result)) mock_padding += frames;
    return mock_release_result;
}
static HRESULT STDMETHODCALLTYPE mock_stop(IAudioClient* self)
{
    (void)self; ++mock_stop_calls;
    return mock_stop_result;
}
static ULONG STDMETHODCALLTYPE mock_client_release(IAudioClient* self)
{
    (void)self; ++mock_com_releases; return 0;
}
static ULONG STDMETHODCALLTYPE mock_render_release(IAudioRenderClient* self)
{
    (void)self; ++mock_com_releases; return 0;
}
static const IAudioClientVtbl mock_client_vtable = {
    .Release = mock_client_release, .GetCurrentPadding = mock_get_padding, .Stop = mock_stop
};
static const IAudioRenderClientVtbl mock_render_vtable = {
    .Release = mock_render_release, .GetBuffer = mock_get_buffer, .ReleaseBuffer = mock_release_buffer
};
static unsigned __stdcall original_output_wrong_thread(void* opaque)
{
    int* result = opaque;
    CellAudioOriginalOutputStatus status;
    float pcm[256] = {0};
    result[0] = ps3_audio_output_original_status(&status);
    result[1] = ps3_audio_output_original_submit128(pcm);
    result[2] = ps3_audio_output_original_close();
    return 0;
}
static int original_output_test(void)
{
#define AUDIO_CHECK(x) do { if (!(x)) { fprintf(stderr, "Original-output assertion failed at line %d: %s\n", __LINE__, #x); return 1; } } while (0)
    IAudioClient client = {&mock_client_vtable};
    IAudioRenderClient render = {&mock_render_vtable};
    CellAudioOriginalOutputStatus status, untouched;
    float pcm[256];
    for (unsigned i = 0; i < 256; ++i) pcm[i] = ((float)i - 128.0f) / 256.0f;
    memset(&untouched, 0xA5, sizeof untouched);
    status = untouched;
    AUDIO_CHECK(ps3_audio_output_original_status(&status) == -1 && !memcmp(&status, &untouched, sizeof status));
    AUDIO_CHECK(ps3_audio_output_original_open() == -1);
    AUDIO_CHECK(ps3_audio_output_claim_original());
    /* Supply already-open synthetic interfaces; no CoCreateInstance/device open. */
    s_wasapi_client = &client; s_wasapi_render = &render; s_wasapi_buf_frames = 128;
    s_wasapi_com_owned = 0; s_wasapi_com_thread = 0; s_wasapi_event = NULL;
    s_original_output_thread = GetCurrentThreadId(); s_original_output_state = 2;
    s_original_output_submitted = s_original_output_consumed = 0;
    AUDIO_CHECK(ps3_audio_output_original_open() == -1);
    AUDIO_CHECK(ps3_audio_output_original_status(NULL) == -1);
    AUDIO_CHECK(ps3_audio_output_original_submit128(NULL) == -1);
    AUDIO_CHECK(ps3_audio_output_original_status(&status) == 0 && status.capacity_frames == 128 &&
                status.available_frames == 128 && !status.submitted_frames && !status.consumed_frames);
    AUDIO_CHECK(ps3_audio_output_original_submit128(pcm) == 1);
    AUDIO_CHECK(mock_get_calls == 1 && mock_release_calls == 1 && !memcmp(mock_output, pcm, sizeof pcm));
    AUDIO_CHECK(ps3_audio_output_original_status(&status) == 0 && status.available_frames == 0 &&
                status.submitted_frames == 128 && status.consumed_frames == 0);
    AUDIO_CHECK(ps3_audio_output_original_submit128(pcm) == 0 && mock_get_calls == 1 && mock_release_calls == 1);
    mock_padding = 64;
    AUDIO_CHECK(ps3_audio_output_original_status(&status) == 0 && status.consumed_frames == 64 && status.available_frames == 64);
    mock_padding = 80; status = untouched;
    AUDIO_CHECK(ps3_audio_output_original_status(&status) == -1 && !memcmp(&status, &untouched, sizeof status));
    mock_padding = 129;
    AUDIO_CHECK(ps3_audio_output_original_status(&status) == -1);
    mock_padding = 0;
    AUDIO_CHECK(ps3_audio_output_original_status(&status) == 0 && status.consumed_frames == 128);
    mock_padding_result = E_FAIL; status = untouched;
    AUDIO_CHECK(ps3_audio_output_original_status(&status) == -1 && !memcmp(&status, &untouched, sizeof status));
    AUDIO_CHECK(ps3_audio_output_original_submit128(pcm) == -1 && mock_get_calls == 1);
    mock_padding_result = S_OK; mock_get_result = E_FAIL;
    AUDIO_CHECK(ps3_audio_output_original_submit128(pcm) == -1 && mock_release_calls == 1 && s_original_output_submitted == 128);
    mock_get_result = S_OK; mock_release_result = E_FAIL;
    AUDIO_CHECK(ps3_audio_output_original_submit128(pcm) == -1 && mock_release_calls == 2 && s_original_output_submitted == 128);
    mock_release_result = S_OK;
    int foreign[3] = {0};
    HANDLE worker = (HANDLE)_beginthreadex(NULL, 0, original_output_wrong_thread, foreign, 0, NULL);
    AUDIO_CHECK(worker && WaitForSingleObject(worker, 5000) == WAIT_OBJECT_0);
    CloseHandle(worker);
    AUDIO_CHECK(foreign[0] == -1 && foreign[1] == -1 && foreign[2] == -1);
    AUDIO_CHECK(s_original_output_state == 2 && mock_com_releases == 0);
    /* Close discards unread endpoint frames; it cannot manufacture consumption. */
    AUDIO_CHECK(ps3_audio_output_original_submit128(pcm) == 1 && s_original_output_submitted == 256);
    AUDIO_CHECK(ps3_audio_output_original_status(&status) == 0 && status.consumed_frames == 128);
    AUDIO_CHECK(ps3_audio_output_original_close() == 0 && mock_stop_calls && mock_com_releases == 2);
    AUDIO_CHECK(s_original_output_consumed == 128 && !s_original_output_state && !s_wasapi_client && !s_wasapi_render);
    AUDIO_CHECK(ps3_audio_output_original_close() == -1);
    ps3_audio_output_release_original();
    AUDIO_CHECK(s_audio_output_owner == 0);
    puts("Verified synthetic original-output ownership, thread affinity, PCM transfer, backpressure and measured consumption");
#undef AUDIO_CHECK
    return 0;
}

static int original_output_real_test(void)
{
    const float pcm[256] = {0};
    CellAudioOriginalOutputStatus status;
    u64 submitted = 0, consumed = 0;
    u32 capacity = 0;
    int failed = 0;
    if (!ps3_audio_output_claim_original()) {
        fprintf(stderr, "Real original-output test could not claim the output\n");
        return 1;
    }
    if (ps3_audio_output_original_open() < 0) {
        fprintf(stderr, "Real original-output test could not open the WASAPI endpoint\n");
        ps3_audio_output_release_original();
        return 1;
    }
    const ULONGLONG deadline = GetTickCount64() + 2000;
    while (consumed < 512) {
        if (ps3_audio_output_original_status(&status) < 0 ||
            status.submitted_frames != submitted || status.consumed_frames < consumed ||
            status.consumed_frames > submitted || status.available_frames > status.capacity_frames ||
            (capacity && capacity != status.capacity_frames)) {
            fprintf(stderr, "Real original-output test received an invalid endpoint status\n");
            failed = 1; break;
        }
        capacity = status.capacity_frames;
        consumed = status.consumed_frames;
        if (consumed == 512) break;
        if (GetTickCount64() >= deadline) {
            fprintf(stderr, "Real original-output test timed out: submitted=%llu consumed=%llu\n",
                    (unsigned long long)submitted, (unsigned long long)consumed);
            failed = 1; break;
        }
        if (submitted < 512) {
            const int accepted = ps3_audio_output_original_submit128(pcm);
            if (accepted < 0) {
                fprintf(stderr, "Real original-output test could not submit PCM\n");
                failed = 1; break;
            }
            if (accepted) submitted += 128;
        }
        Sleep(1);
    }
    if (ps3_audio_output_original_close() < 0) {
        fprintf(stderr, "Real original-output test could not stop the WASAPI endpoint\n");
        failed = 1;
    }
    ps3_audio_output_release_original();
    if (!failed) printf("Verified real WASAPI endpoint consumption: submitted=%llu consumed=%llu capacity=%u frames (silent PCM, not an audibility test)\n",
                        (unsigned long long)submitted, (unsigned long long)consumed, capacity);
    return failed;
}
#endif

static void sample(float* where, float value)
{
    uint32_t bits; memcpy(&bits, &value, 4);
    uint8_t* bytes = (uint8_t*)where;
    for (unsigned i = 0; i < 4; ++i) bytes[i] = (uint8_t)(bits >> (24 - i * 8));
}
int main(int argc, char** argv)
{
#if AUDIO_BACKEND_WASAPI
    if (argc == 2 && !strcmp(argv[1], "original_output")) return original_output_test();
    if (argc == 2 && !strcmp(argv[1], "original_output_real")) return original_output_real_test();
#endif
    if (argc == 2 && !strcmp(argv[1], "device_missing")) {
        audio_backend_submit(s_mix_buffer, CELL_AUDIO_BLOCK_SAMPLES);
        return 1;
    }
#ifdef _WIN32
    /* An immediate stop exercises both ends of the mixer on the same
     * thread, without opening a device or entering the mixing loop. */
    const int priority = GetThreadPriority(GetCurrentThread());
    for (int pass = 0; pass < 2; ++pass) {
        if (s_mix_thread_running || audio_mix_thread_func(NULL) ||
            GetThreadPriority(GetCurrentThread()) != priority) return 30;
    }
#endif
    if (vm_init() || vm_commit(0x30000, 0x10000)) return 1;
    mutex_init(&s_audio_mutex); s_audio_initialized = 1;
    for (unsigned channels = 2; channels <= 8; channels += 6) {
        for (unsigned blocks = 8; blocks <= 32; blocks *= 2) {
            vm_write64(0x30000, channels); vm_write64(0x30008, blocks);
            vm_write64(0x30010, 0);
            if (cellAudioPortOpen((void*)0x30000, (void*)0x30100)) return 2;
            AudioPortSlot* port = &s_ports[0];
            for (unsigned ch = 0; ch < channels; ++ch) sample(port->buffer + ch * channels + ch, 0.25f);
            audio_mix_one_block();
            if (port->read_index || ld_be_f32(port->buffer) != 0.25f) return 3;
            if (cellAudioPortStart(0) || cellAudioPortStart(0) != CELL_AUDIO_ERROR_PORT_ALREADY_RUN) return 4;
            if (ld_be_f32(port->buffer) != 0) return 13;
            for (unsigned ch = 0; ch < channels; ++ch) sample(port->buffer + ch * channels + ch, 0.25f);
            audio_mix_one_block();
            for (unsigned ch = 0; ch < channels; ++ch) {
                float expected[2] = {0, 0};
                if (channels == 2) expected[ch] = 0.25f;
                else if (ch < 2) expected[ch] = 0.17675f;
                else if (ch == 2) expected[0] = expected[1] = 0.125f;
                else if (ch > 3) expected[ch & 1] = 0.125f;
                for (unsigned side = 0; side < 2; ++side)
                    if (fabsf(s_mix_buffer[ch * 2 + side] - expected[side]) > 0.000001f) return 5;
            }
            for (unsigned i = 0; i < 256 * channels; ++i) if (port->buffer[i] != 0) return 6;
            if (port->read_index != 1 || vm_read64((u32)port->read_idx_addr) != 1) return 7;
            if (cellAudioPortStop(0) || cellAudioPortStop(0) != CELL_AUDIO_ERROR_PORT_NOT_RUN) return 8;
            audio_mix_one_block();
            if (port->read_index != 1) return 9;
            if (cellAudioPortStart(0)) return 10;
            for (unsigned i = 1; i < blocks * 3; ++i) audio_mix_one_block();
            if (port->read_index != blocks * 3 || vm_read64((u32)port->read_idx_addr)) return 11;
            port->param.level = 0;
            sample(port->buffer, 0.25f); audio_mix_one_block();
            for (unsigned i = 0; i < 512; ++i) if (s_mix_buffer[i] != 0) return 14;
            port->param.level = 1;
            sample(port->buffer + 256 * channels, 2.0f);
            sample(port->buffer + 256 * channels + 1, -2.0f);
            audio_mix_one_block();
            if (s_mix_buffer[0] != 1 || s_mix_buffer[1] != -1) return 15;
            if (cellAudioPortClose(0) || cellAudioPortStart(0) != CELL_AUDIO_ERROR_PORT_NOT_OPEN ||
                cellAudioPortStop(0) != CELL_AUDIO_ERROR_PORT_NOT_RUN ||
                cellAudioPortStart(8) != CELL_AUDIO_ERROR_PARAM || cellAudioPortStop(8) != CELL_AUDIO_ERROR_PARAM ||
                cellAudioPortClose(8) != CELL_AUDIO_ERROR_PARAM) return 12;
        }
    }
    s_audio_initialized = 0; mutex_destroy(&s_audio_mutex); vm_shutdown();
    puts("Verified BE PCM lanes, stereo matrix, LFE exclusion, block clearing, wraps and port lifecycle");
    return 0;
}
