#pragma once

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef void CURL;

typedef enum CURLcode
{
    CURLE_OK = 0,
    CURLE_FAILED_INIT,
    CURLE_COULDNT_CONNECT,
} CURLcode;

typedef struct curl_slist
{
    char *data;
    struct curl_slist *next;
} curl_slist;

typedef enum CURLoption
{
    CURLOPT_URL = 10000,
    CURLOPT_POST,
    CURLOPT_POSTFIELDS,
    CURLOPT_HTTPHEADER,
    CURLOPT_USERNAME,
    CURLOPT_PASSWORD,
    CURLOPT_HTTPAUTH,
    CURLOPT_CAINFO,
    CURLOPT_TIMEOUT,
    CURLOPT_WRITEFUNCTION,
    CURLOPT_WRITEDATA,
} CURLoption;

typedef enum CURLINFO
{
    CURLINFO_RESPONSE_CODE = 20000,
} CURLINFO;

#define CURLAUTH_BASIC 1
#define CURL_GLOBAL_DEFAULT 0

typedef size_t (*curl_write_callback)(char *ptr, size_t size, size_t nmemb,
                                      void *userdata);

CURL *curl_easy_init(void);
CURLcode curl_easy_setopt(CURL *curl, CURLoption option, ...);
CURLcode curl_easy_perform(CURL *curl);
CURLcode curl_easy_getinfo(CURL *curl, CURLINFO info, ...);
void curl_easy_cleanup(CURL *curl);
const char *curl_easy_strerror(CURLcode code);
char *curl_easy_escape(CURL *curl, const char *string, int length);
void curl_free(void *ptr);
struct curl_slist *curl_slist_append(struct curl_slist *list, const char *string);
void curl_slist_free_all(struct curl_slist *list);
CURLcode curl_global_init(long flags);

#ifdef __cplusplus
}
#endif
