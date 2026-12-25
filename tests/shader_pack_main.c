/* The kept shaders of rsx_d3d12_shader_pack.h: only exact sources hit, whole
 * records survive a session, and a damaged or foreign file is never served. */
#include "rsx_d3d12_shader_pack.h"

static int failures;
static void check(int ok, const char* what) { if (!ok) { fprintf(stderr, "FAIL %s\n", what); ++failures; } }
static ShaderPack pack;
static const char* path = "shader-pack-test.bin";

static int holds(const char* target, const char* source, const char* code)
{
    uint32_t n = 0;
    const void* got = shader_pack_find(&pack, target, source, (uint32_t)strlen(source), &n);
    return code ? got && n == strlen(code) && !memcmp(got, code, n) : !got;
}
static void add(const char* target, const char* source, const char* code)
{
    shader_pack_add(&pack, target, source, (uint32_t)strlen(source), code, strlen(code));
}
static long length(void)
{
    FILE* f = _fsopen(path, "rb", _SH_DENYNO);
    if (!f) return -1;
    fseek(f, 0, SEEK_END);
    const long n = ftell(f);
    fclose(f);
    return n;
}
static void damage(long at, int keep)
{
    FILE* f = fopen(path, "r+b");
    if (!f) { check(0, "reopen for damage"); return; }
    if (keep) { int c; fseek(f, at, SEEK_SET); c = fgetc(f); fseek(f, at, SEEK_SET); fputc(c ^ 1, f); }
    else check(!_chsize_s(_fileno(f), at), "truncate");
    fclose(f);
}
static void fresh(void)
{
    remove(path);
    shader_pack_open(&pack, path, 7);
    add("vs_5_0", "source one", "code one");
    add("ps_5_0", "source two", "code two!");
    add("ps_5_0", "source three", "code three");
    shader_pack_close(&pack);
}

int main(void)
{
    static ShaderPack other;
    /* Without a file the pack still serves the session. */
    add("vs_5_0", "a", "A");
    check(holds("vs_5_0", "a", "A") && !pack.file, "memory only");
    check(holds("ps_5_0", "a", NULL), "target is part of the key");
    check(holds("vs_5_0", "b", NULL), "another source of the same length");
    add("vs_5_0", "a", "B");
    check(holds("vs_5_0", "a", "A"), "the first result stays");
    add("vs_5_0", "", "A"); add("vs_5_0", "c", ""); add("target_too_long", "d", "D");
    check(pack.used == 1, "invalid records are refused");
    shader_pack_close(&pack);

    fresh();
    const long whole = length();
    shader_pack_open(&pack, path, 7);
    check(pack.used == 3 && holds("vs_5_0", "source one", "code one") && holds("ps_5_0", "source two", "code two!") &&
          holds("ps_5_0", "source three", "code three") && holds("ps_5_0", "source one", NULL), "kept across sessions");
    /* A second session reads what is there and adds nothing. */
    shader_pack_open(&other, path, 7);
    check(other.used == 3 && !other.file, "second session is read-only");
    shader_pack_add(&other, "vs_5_0", "from other", 10, "x", 1);
    shader_pack_close(&other);
    check(length() == whole, "second session leaves the file alone");
    add("vs_5_0", "source four", "code four");
    shader_pack_close(&pack);
    shader_pack_open(&pack, path, 7);
    check(pack.used == 4 && holds("vs_5_0", "source four", "code four"), "appended behind earlier records");
    shader_pack_close(&pack);

    /* A record cut anywhere is dropped and its place reused. */
    for (long cut = whole - 1; cut > (long)sizeof(ShaderPackHeader); cut -= 7) {
        fresh();
        damage(cut, 0);
        shader_pack_open(&pack, path, 7);
        check(pack.used < 3 && holds("ps_5_0", "source three", NULL), "cut record");
        add("ps_5_0", "source three", "code three");
        const uint32_t used = pack.used;
        shader_pack_close(&pack);
        shader_pack_open(&pack, path, 7);
        check(pack.used == used && holds("ps_5_0", "source three", "code three"), "recovered after a cut");
        shader_pack_close(&pack);
    }
    /* A changed byte anywhere in the last record never reaches a caller. */
    for (long at = whole - (long)(sizeof(ShaderPackRecord) + 12 + 10); at < whole; ++at) {
        fresh();
        damage(at, 1);
        shader_pack_open(&pack, path, 7);
        check(holds("vs_5_0", "source one", "code one") && holds("ps_5_0", "source two", "code two!") &&
              holds("ps_5_0", "source three", NULL), "changed byte");
        shader_pack_close(&pack);
    }
    fresh();
    shader_pack_open(&pack, path, 8);
    check(!pack.used && pack.file && holds("vs_5_0", "source one", NULL), "another compiler starts again");
    shader_pack_close(&pack);
    check(length() == (long)sizeof(ShaderPackHeader), "file restarted");
    shader_pack_open(&pack, "missing-directory/pack.bin", 7);
    check(!pack.file && !pack.used, "unusable path");
    shader_pack_close(&pack);
    remove(path);
    if (!failures) printf("shader pack ok\n");
    return failures != 0;
}
