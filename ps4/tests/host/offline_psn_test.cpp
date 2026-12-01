/*
 * Offline verification for the local PSN preflight.
 *
 * This translation unit includes the real ps4/psn.cpp. Only the PS4, Chiaki,
 * curl and json-c dependencies are replaced by tests/host/stubs.cpp, and the
 * data directory is redirected into build/hosttest/runtime. The streaming
 * backend is not included or touched.
 */

#include <pthread.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include <string>

#ifdef _WIN32
#include <direct.h>
#define mkdir(path, mode) _mkdir(path)
#define setenv(name, value, overwrite) _putenv_s(name, value)
#endif

#include "../../app.h"

#undef RP_DATA_DIR
#define RP_DATA_DIR "build/hosttest/runtime"

#include "../../psn.cpp"

static int failures = 0;
static int checks = 0;

#define CHECK(condition) \
    do { \
        checks++; \
        if (!(condition)) { \
            printf("FAIL line %d: %s\n", __LINE__, #condition); \
            failures++; \
        } \
    } while (0)

static void check_contains(const char *text, const char *needle, int line)
{
    checks++;
    if (!text || !needle || !strstr(text, needle))
    {
        printf("FAIL line %d: expected %s in %s\n",
               line, needle ? needle : "<null>", text ? text : "<null>");
        failures++;
    }
}

#define CHECK_CONTAINS(text, needle) check_contains((text), (needle), __LINE__)

static const char *kAccess = "access-token-0123456789abcdef";
static const char *kRefresh = "refresh-token-0123456789abcdef";
static const char *kAccount = "AAECAwQFBgc=";

static std::string runtime_file(const char *name)
{
    return std::string(RP_DATA_DIR) + "/" + name;
}

static void write_bytes(const char *path, const void *data, size_t size)
{
    FILE *file = fopen(path, "wb");
    if (!file)
    {
        printf("FAIL: cannot write %s\n", path);
        failures++;
        return;
    }
    if (size && fwrite(data, 1, size, file) != size)
    {
        printf("FAIL: short write %s\n", path);
        failures++;
    }
    fclose(file);
}

static void write_text(const char *path, const std::string &text)
{
    write_bytes(path, text.data(), text.size());
}

static void write_token(const std::string &access, const std::string &refresh = "")
{
    std::string text = access + "\n";
    if (!refresh.empty())
        text += refresh + "\n";
    write_text(RP_PSN_TOKEN_FILE, text);
}

static void write_ca(size_t size)
{
    std::string text(size, 'C');
    write_text(RP_CA_FILE, text);
}

static void reset_files()
{
    mkdir(RP_DATA_DIR, 0777);
    remove(RP_PSN_TOKEN_FILE);
    remove(RP_CA_FILE);
    std::string log = runtime_file("rp.log");
    remove(log.c_str());
}

static RpPsnPreflight run_preflight(const char *account, const char *duid)
{
    RpPsnPreflight result;
    memset(&result, 0, sizeof(result));
    rp_psn_preflight(account, duid, &result);
    return result;
}

static std::string make_duid()
{
    uint8_t uid[32];
    for (size_t index = 0; index < sizeof(uid); index++)
        uid[index] = (uint8_t)index;
    char text[RP_PSN_DUID_MAX];
    rp_psn_duid_to_hex(uid, text);
    return std::string(text);
}

static void test_token_file()
{
    printf("token file\n");
    reset_files();

    CHECK(!rp_psn_token_present());

    char token[RP_PSN_TOKEN_MAX];
    char refresh[RP_PSN_TOKEN_MAX];
    char error[192];

    write_token(kAccess, kRefresh);
    error[0] = 0;
    CHECK(rp_psn_read_token(token, sizeof(token), error, sizeof(error)));
    CHECK(strcmp(token, kAccess) == 0);
    CHECK(error[0] == 0);
    CHECK(rp_psn_token_present());
#ifndef _WIN32
    struct stat token_info;
    CHECK(stat(RP_PSN_TOKEN_FILE, &token_info) == 0);
    CHECK((token_info.st_mode & 0777) == 0600);
#endif

    refresh[0] = 0;
    CHECK(rp_psn_read_refresh_token(refresh, sizeof(refresh)));
    CHECK(strcmp(refresh, kRefresh) == 0);

    write_token(kAccess);
    CHECK(rp_psn_read_token(token, sizeof(token), error, sizeof(error)));
    CHECK(!rp_psn_read_refresh_token(refresh, sizeof(refresh)));

    remove(RP_PSN_TOKEN_FILE);
    error[0] = 0;
    CHECK(!rp_psn_read_token(token, sizeof(token), error, sizeof(error)));
    CHECK_CONTAINS(error, "PSN-Token fehlt");
    CHECK(!rp_psn_token_present());

    write_text(RP_PSN_TOKEN_FILE, "");
    CHECK(!rp_psn_token_present());
    error[0] = 0;
    CHECK(!rp_psn_read_token(token, sizeof(token), error, sizeof(error)));
    CHECK_CONTAINS(error, "zu kurz");

    write_token("short");
    error[0] = 0;
    CHECK(!rp_psn_read_token(token, sizeof(token), error, sizeof(error)));
    CHECK_CONTAINS(error, "zu kurz");

    write_text(RP_PSN_TOKEN_FILE, std::string(kAccess) + "\r\n" +
                                  std::string(kRefresh) + "\r\n");
    CHECK(rp_psn_read_token(token, sizeof(token), error, sizeof(error)));
    CHECK(strcmp(token, kAccess) == 0);
    CHECK(rp_psn_read_refresh_token(refresh, sizeof(refresh)));
    CHECK(strcmp(refresh, kRefresh) == 0);

    write_text(RP_PSN_TOKEN_FILE, std::string("  ") + kAccess + "  \n  " +
                                  kRefresh + "  \n");
    CHECK(rp_psn_read_token(token, sizeof(token), error, sizeof(error)));
    CHECK(strcmp(token, kAccess) == 0);
    CHECK(rp_psn_read_refresh_token(refresh, sizeof(refresh)));
    CHECK(strcmp(refresh, kRefresh) == 0);

    write_token("short");
    CHECK(!rp_psn_read_refresh_token(refresh, sizeof(refresh)));
}

static void test_account_id()
{
    printf("base64 account id\n");
    char detail[160];

    CHECK(rp_psn_account_id_valid(kAccount, detail, sizeof(detail)));
    CHECK_CONTAINS(detail, "8 Bytes");

    CHECK(rp_psn_account_id_valid("  AAECAwQFBgc=  ", detail, sizeof(detail)));
    CHECK_CONTAINS(detail, "8 Bytes");

    CHECK(!rp_psn_account_id_valid("AAECAwQFBg==", detail, sizeof(detail)));
    CHECK_CONTAINS(detail, "8 erwartet");

    CHECK(!rp_psn_account_id_valid("AAECAwQFBgcI", detail, sizeof(detail)));

    CHECK(!rp_psn_account_id_valid("!!!!", detail, sizeof(detail)));
    CHECK_CONTAINS(detail, "Base64 ungueltig");

    CHECK(!rp_psn_account_id_valid("", detail, sizeof(detail)));
    CHECK_CONTAINS(detail, "fehlt");

    CHECK(!rp_psn_account_id_valid("   ", detail, sizeof(detail)));
    CHECK_CONTAINS(detail, "leer");

    CHECK(!rp_psn_account_id_valid(0, detail, sizeof(detail)));
    CHECK_CONTAINS(detail, "fehlt");
}

static void test_duid()
{
    printf("duid\n");
    uint8_t uid[32];
    for (size_t index = 0; index < sizeof(uid); index++)
        uid[index] = (uint8_t)index;

    char text[RP_PSN_DUID_MAX];
    rp_psn_duid_to_hex(uid, text);
    CHECK(strlen(text) == 64);
    CHECK(strncmp(text, "0001020304050607", 16) == 0);

    uint8_t round_trip[32];
    CHECK(rp_psn_duid_from_hex(text, round_trip));
    CHECK(memcmp(uid, round_trip, sizeof(uid)) == 0);

    std::string upper(text);
    for (size_t index = 0; index < upper.size(); index++)
    {
        if (upper[index] >= 'a' && upper[index] <= 'f')
            upper[index] = (char)(upper[index] - 'a' + 'A');
    }
    CHECK(rp_psn_duid_from_hex(upper.c_str(), round_trip));

    std::string too_short(63, '0');
    std::string too_long(65, '0');
    std::string bad = text;
    bad[0] = 'z';
    CHECK(!rp_psn_duid_from_hex(too_short.c_str(), round_trip));
    CHECK(!rp_psn_duid_from_hex(too_long.c_str(), round_trip));
    CHECK(!rp_psn_duid_from_hex(bad.c_str(), round_trip));
    CHECK(!rp_psn_duid_from_hex(0, round_trip));

    std::string zero(64, '0');
    CHECK(rp_psn_duid_from_hex(zero.c_str(), round_trip));
}

static void test_preflight()
{
    printf("preflight\n");
    reset_files();
    write_ca(2048);
    write_token(kAccess, kRefresh);
    const std::string duid = make_duid();

    RpPsnPreflight all = run_preflight(kAccount, duid.c_str());
    CHECK(all.ready());
    CHECK(all.ca_ok);
    CHECK(all.token_ok);
    CHECK(all.refresh_ok);
    CHECK(all.account_ok);
    CHECK(all.duid_ok);
    CHECK_CONTAINS(all.ca_detail, "CA-Bundle bereit");
    CHECK_CONTAINS(all.token_detail, "Access-Token vorhanden");
    CHECK_CONTAINS(all.refresh_detail, "Refresh-Token vorhanden");
    CHECK_CONTAINS(all.account_detail, "Base64 OK");
    CHECK_CONTAINS(all.duid_detail, "64 Hex-Zeichen");
    CHECK(!strstr(all.token_detail, kAccess));
    CHECK(!strstr(all.refresh_detail, kRefresh));

    /* A missing refresh token is optional and must not block the start. */
    write_token(kAccess);
    RpPsnPreflight optional = run_preflight(kAccount, duid.c_str());
    CHECK(optional.ready());
    CHECK(optional.token_ok);
    CHECK(!optional.refresh_ok);
    CHECK_CONTAINS(optional.refresh_detail, "fehlt");

    /* Missing access token blocks, and refresh is not reported as usable. */
    remove(RP_PSN_TOKEN_FILE);
    RpPsnPreflight no_token = run_preflight(kAccount, duid.c_str());
    CHECK(!no_token.ready());
    CHECK(!no_token.token_ok);
    CHECK(!no_token.refresh_ok);
    CHECK_CONTAINS(no_token.token_detail, "PSN-Token fehlt");
    CHECK_CONTAINS(no_token.refresh_detail, "ohne Access-Token");

    /* A short token file is a readable file but not a valid access token. */
    write_token("short");
    RpPsnPreflight short_token = run_preflight(kAccount, duid.c_str());
    CHECK(!short_token.ready());
    CHECK(!short_token.token_ok);
    CHECK_CONTAINS(short_token.token_detail, "zu kurz");

    write_token(kAccess, kRefresh);
    RpPsnPreflight bad_account = run_preflight("AAAA", duid.c_str());
    CHECK(!bad_account.ready());
    CHECK(!bad_account.account_ok);
    CHECK_CONTAINS(bad_account.account_detail, "8 erwartet");

    RpPsnPreflight no_account = run_preflight("", duid.c_str());
    CHECK(!no_account.ready());
    CHECK(!no_account.account_ok);
    CHECK_CONTAINS(no_account.account_detail, "fehlt");

    std::string zero_duid(64, '0');
    RpPsnPreflight zero = run_preflight(kAccount, zero_duid.c_str());
    CHECK(!zero.ready());
    CHECK(!zero.duid_ok);
    CHECK_CONTAINS(zero.duid_detail, "leer");

    std::string short_duid(63, '0');
    RpPsnPreflight bad_duid = run_preflight(kAccount, short_duid.c_str());
    CHECK(!bad_duid.ready());
    CHECK(!bad_duid.duid_ok);
    CHECK_CONTAINS(bad_duid.duid_detail, "64-stelliger");

    remove(RP_CA_FILE);
    RpPsnPreflight no_ca = run_preflight(kAccount, duid.c_str());
    CHECK(!no_ca.ready());
    CHECK(!no_ca.ca_ok);
    CHECK_CONTAINS(no_ca.ca_detail, "CA-Bundle");

    write_ca(16);
    RpPsnPreflight small_ca = run_preflight(kAccount, duid.c_str());
    CHECK(!small_ca.ready());
    CHECK(!small_ca.ca_ok);

    /* Calling again after a failure must not retain old OK flags. */
    write_ca(2048);
    RpPsnPreflight recovered = run_preflight(kAccount, duid.c_str());
    CHECK(recovered.ready());
    remove(RP_PSN_TOKEN_FILE);
    RpPsnPreflight failed_again = run_preflight(kAccount, duid.c_str());
    CHECK(!failed_again.ready());
    CHECK(!failed_again.token_ok);
}

struct StackContext
{
    const char *account;
    const char *duid;
    RpPsnPreflight result;
};

static void *stack_preflight(void *argument)
{
    StackContext *context = (StackContext *)argument;
    context->result = run_preflight(context->account, context->duid);
    return 0;
}

static void test_stack_headroom()
{
    printf("stack headroom\n");
    reset_files();
    write_ca(2048);
    write_token(kAccess, kRefresh);
    const std::string duid = make_duid();

    pthread_attr_t attributes;
    CHECK(pthread_attr_init(&attributes) == 0);
    const size_t requested = 64 * 1024;
    int set_result = pthread_attr_setstacksize(&attributes, requested);
    CHECK(set_result == 0);
    size_t configured = 0;
    CHECK(pthread_attr_getstacksize(&attributes, &configured) == 0);
    CHECK(configured >= requested);

    StackContext context;
    context.account = kAccount;
    context.duid = duid.c_str();
    memset(&context.result, 0, sizeof(context.result));

    pthread_t thread;
    int create_result = pthread_create(&thread, &attributes, stack_preflight, &context);
    CHECK(create_result == 0);
    if (create_result == 0)
        CHECK(pthread_join(thread, 0) == 0);
    pthread_attr_destroy(&attributes);

    CHECK(context.result.ready());
    printf("  preflight ran on a %u KiB thread stack\n",
           (unsigned)(configured / 1024));
}

int main()
{
    test_token_file();
    test_account_id();
    test_duid();
    test_preflight();
    test_stack_headroom();

    if (failures)
    {
        printf("\nFAIL: %d of %d checks failed\n", failures, checks);
        return 1;
    }
    printf("\nPASS: %d checks\n", checks);
    return 0;
}
