#include "core/catalog_parse.h"
#include "core/http.h"
#include "core/synth.h"
#include "core/wav.h"
#include "core/util.h"
#include "core/zip.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static void test_versions(void)
{
    assert(version_compare("v1.2.0", "1.2.0") == 0);
    assert(version_compare("1.10.0", "1.9.9") > 0);
    assert(version_compare("v1.0", "1.0.1") < 0);
    assert(version_compare("1.2.0", "1.2.0-dev.3") > 0);
    assert(version_compare("1.2.0-dev.10", "1.2.0-dev.9") > 0);
    assert(version_compare("1.2.1-dev.1", "1.2.0") > 0);
}

static void test_urls(void)
{
    char name[64];
    url_filename("https://x.com/a/My%20Game.cia?token=1", name, sizeof(name));
    assert(!strcmp(name, "My Game.cia"));
    url_filename("https://x.com/a/..%2F..%2Fboot.firm", name, sizeof(name));
    assert(!strchr(name, '/'));
    url_filename("https://example.com", name, sizeof(name));
    assert(!strcmp(name, "download.bin"));
    url_filename("https://example.com/x/..", name, sizeof(name));
    assert(!strcmp(name, "download.bin"));
    assert(url_is_http("HTTPS://a"));
    assert(!url_is_http("ftp://a"));
    assert(!url_is_http("https://"));
    assert(has_extension("A.CIA", ".cia"));
    assert(!has_extension(".cia", ".cia"));
}

static void test_cia(void)
{
    /* header 0x2040, certificates 0xA00, ticket 0x350: sections are 64-aligned */
    static unsigned char file[0x2040 + 0xA00 + 0x380 + 0x400];
    unsigned offset = 0x2040 + 0xA00 + 0x380;
    memcpy(file, "\x20\x20\0\0", 4);
    memcpy(file + 8, "\x00\x0A\0\0", 4);
    memcpy(file + 12, "\x50\x03\0\0", 4);
    memcpy(file + offset, "\x00\x01\x00\x04", 4);
    memcpy(file + offset + 0x140 + 0x4C, "\x00\x04\x00\x00\x01\xCE\x4B\x00", 8);
    file[offset + 0x140 + 0x9D] = 7;
    FILE *f = fopen("t.cia", "wb");
    fwrite(file, 1, sizeof(file), f);
    fclose(f);
    uint64_t id = 0;
    uint16_t version = 0;
    assert(cia_read_info("t.cia", &id, &version));
    assert(id == 0x0004000001CE4B00ULL && version == 7);
    f = fopen("t.cia", "wb");
    fwrite("nope", 1, 4, f);
    fclose(f);
    assert(!cia_read_info("t.cia", &id, &version));
    remove("t.cia");
}

static void test_catalog(void)
{
    Catalog c;
    assert(catalog_parse("{\"items\":[{\"id\":\"1\",\"name\":\"Juego\",\"type\":\"game\",\"official\":true,"
                         "\"version\":\"v2\",\"downloads\":[{\"format\":\"cia\",\"url\":\"https://a/b.cia\","
                         "\"size\":10},{\"format\":\"3dsx\",\"url\":\"javascript:x\"}]},{\"name\":\"no id\"}]}", &c));
    assert(c.count == 1 && c.items[0].official && c.items[0].type == 0);
    assert(c.items[0].cia.size == 10 && !c.items[0].dsx.url[0]);
    catalog_free(&c);
    assert(!catalog_parse("<html>", &c));
    assert(!catalog_parse("{}", &c));

    char tag[32];
    Download cia, dsx;
    assert(release_parse("[{\"tag_name\":\"v1.1.0\",\"assets\":[]},{\"tag_name\":\"v1.2.0-dev.1\",\"assets\":"
                         "[{\"name\":\"a.cia\",\"browser_download_url\":\"https://a/a.cia\",\"size\":5}]},"
                         "{\"tag_name\":\"v9.0.0\",\"draft\":true}]", tag, sizeof(tag), &cia, &dsx));
    assert(!strcmp(tag, "v1.2.0-dev.1") && cia.size == 5 && !dsx.url[0]);
    assert(!release_parse("{\"message\":\"Not Found\"}", tag, sizeof(tag), &cia, &dsx));

    char small[4];
    utf8_copy(small, sizeof(small), "ab\xc3\xb1");
    assert(!strcmp(small, "ab"));
}

static void test_zip(void)
{
    char error[128] = "";
    assert(system("rm -rf zt zt.zip zbad.zip zo && mkdir -p zt/sub && printf 'hola' > zt/a.txt && "
                  "head -c 200000 /dev/zero > zt/sub/big.bin && (cd zt && zip -qr ../zt.zip .)") == 0);
    assert(zip_extract("zt.zip", "zo", NULL, NULL, error, sizeof(error)));
    assert(system("diff -r zt zo") == 0);
    assert(system("python3 -c \"import zipfile; zipfile.ZipFile('zbad.zip','w').writestr('../evil','x')\"") == 0);
    assert(!zip_extract("zbad.zip", "zo", NULL, NULL, error, sizeof(error)));
    assert(access("evil", F_OK) != 0);
    assert(!zip_extract("test_core", "zo", NULL, NULL, error, sizeof(error)));
    assert(system("rm -rf zt zt.zip zbad.zip zo") == 0);
}

static void test_catalog_extras(void)
{
    Catalog catalog;
    assert(catalog_parse("{\"items\":[{\"id\":\"1\",\"name\":\"A\",\"likes\":3,\"dislikes\":-2,\"slug\":\"a\",\"category\":\"puzzle\","
                         "\"featured\":true,\"repo\":\"a/b\"}]}", &catalog));
    assert(catalog.items[0].likes == 3 && !catalog.items[0].dislikes && catalog.items[0].featured);
    assert(catalog.items[0].hasRepo && !strcmp(catalog.items[0].slug, "a"));
    catalog_free(&catalog);
    Version list[2];
    assert(versions_parse("{}", list, 2) == -1);
    assert(versions_parse("{\"versions\":[{\"version\":\"v1\",\"downloads\":[]},"
                          "{\"version\":\"v2\",\"date\":\"2026-01-02\",\"downloads\":[{\"format\":\"cia\",\"url\":\"https://x/a.cia\"}]}]}",
                          list, 2) == 1);
    assert(!strcmp(list[0].version, "v2") && list[0].cia.url[0] && !list[0].dsx.url[0]);
}

static void test_http(void)
{
    HttpRequest r;
    assert(http_parse("PUT /upload?code=0042&name=..%2F..%2Fboot%20x.firm HTTP/1.1\r\ncontent-length: 12\r\n", &r));
    assert(!strcmp(r.method, "PUT") && !strcmp(r.path, "/upload") && !strcmp(r.code, "0042"));
    assert(!strcmp(r.name, "boot x.firm") && r.hasLength && r.length == 12);
    assert(http_parse("GET / HTTP/1.1\r\nHost: a\r\n", &r) && !r.hasLength && !r.name[0]);
    assert(http_parse("PUT /upload?name=.. HTTP/1.1\r\n", &r) && !r.name[0]);
    assert(!http_parse("GET http://x HTTP/1.1", &r));
    assert(!http_parse("hello", &r));
    assert(!http_parse("PUT /upload HTTP/1.1\r\nContent-Length: -1\r\n", &r));
}

static void test_sound(void)
{
    static Synth synth;
    static int16_t out[SYNTH_RATE];
    for (int t = 0; t < SYNTH_TRACKS; t++) {
        synth_start(&synth, t);
        synth_render(&synth, out, SYNTH_RATE);
        int loud = 0;
        for (int i = 0; i < SYNTH_RATE; i++) loud |= out[i] > 2000;
        assert(loud && synth_track_name(t)[0] && synth_length(t) > SYNTH_RATE * 10);
    }
    for (int i = 0; i < SFX_COUNT; i++) {
        size_t n = synth_sfx((Sfx)i, out, SYNTH_RATE);
        assert(n > 0 && n < SYNTH_RATE / 2);
    }
    assert(synth_sfx(SFX_DONE, out, 10) == 10);

    static const unsigned char wav[] = "RIFF\x2c\0\0\0WAVEfmt \x10\0\0\0\x01\0\x02\0\x44\xac\0\0\x10\xb1\x02\0"
                                       "\x04\0\x10\0data\x08\0\0\0\1\0\2\0\3\0\4\0";
    FILE *f = tmpfile();
    assert(f && fwrite(wav, 1, sizeof(wav) - 1, f) == sizeof(wav) - 1);
    rewind(f);
    WavInfo info;
    assert(wav_open(f, &info));
    assert(info.rate == 44100 && info.channels == 2 && info.bits == 16 && info.length == 8);
    assert(fgetc(f) == 1);
    rewind(f);
    fputc('X', f);
    rewind(f);
    assert(!wav_open(f, &info));
    fclose(f);
}

int main(void)
{
    test_catalog_extras();
    test_http();
    test_sound();
    test_versions();
    test_urls();
    test_cia();
    test_catalog();
    test_zip();
    puts("core tests passed");
    return 0;
}
