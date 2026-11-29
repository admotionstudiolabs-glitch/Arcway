#pragma once

#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

enum { ARCWAY_ADDRESS_LIMIT = 4096, ARCWAY_URL_CAPACITY = ARCWAY_ADDRESS_LIMIT * 3 + 64 };

static inline int arcway_web_url(const char *url)
{
    return url && (strncasecmp(url, "https://", 8) == 0 || strncasecmp(url, "http://", 7) == 0);
}

static inline int arcway_address(const char *input, char result[ARCWAY_URL_CAPACITY])
{
    if (!input) return 0;
    while (isspace((unsigned char)*input)) ++input;
    size_t length = strlen(input);
    while (length && isspace((unsigned char)input[length - 1])) --length;
    if (!length || length > ARCWAY_ADDRESS_LIMIT) return 0;

    if (arcway_web_url(input)) {
        snprintf(result, ARCWAY_URL_CAPACITY, "%.*s", (int)length, input);
        return 1;
    }

    const size_t hostLength = strcspn(input, "/?#: \t\r\n");
    const int local = hostLength == 9 && strncasecmp(input, "localhost", 9) == 0;
    int hasSpace = 0;
    for (size_t index = 0; index < length; ++index) {
        if (isspace((unsigned char)input[index])) {
            hasSpace = 1;
            break;
        }
    }
    if (!hasSpace && (local || memchr(input, '.', hostLength))) {
        snprintf(result, ARCWAY_URL_CAPACITY, "%s://%.*s", local ? "http" : "https",
                 (int)length, input);
        return 1;
    }

    const char prefix[] = "https://duckduckgo.com/?q=";
    const char hex[] = "0123456789ABCDEF";
    memcpy(result, prefix, sizeof prefix - 1);
    char *output = result + sizeof prefix - 1;
    for (size_t index = 0; index < length; ++index) {
        const unsigned char byte = (unsigned char)input[index];
        if ((byte >= 'a' && byte <= 'z') || (byte >= 'A' && byte <= 'Z') ||
            (byte >= '0' && byte <= '9') || strchr("-._~", byte)) {
            *output++ = (char)byte;
        } else {
            *output++ = '%';
            *output++ = hex[byte >> 4];
            *output++ = hex[byte & 15];
        }
    }
    *output = '\0';
    return 1;
}

static const char arcway_home_url[] = "arcway://home/";
static const char arcway_home[] =
    "<!doctype html><html lang='en'><meta charset='utf-8'>"
    "<meta name='viewport' content='width=device-width, initial-scale=1'>"
    "<meta http-equiv='Content-Security-Policy' content=\"default-src 'none'; style-src 'unsafe-inline'\">"
    "<meta name='color-scheme' content='dark'><title>Arcway Web</title>"
    "<style>"
    "html{background:#080f20;color:#edf4ff;font-family:system-ui,sans-serif}"
    "body{margin:0;min-height:100vh;display:grid;place-items:center;"
    "background:radial-gradient(ellipse at 75% 22%,#182f57,transparent 57%)}"
    "main{width:min(70ch,calc(100% - 48px));padding-bottom:3rem}"
    "h1{font-size:clamp(2.5rem,6vw,5rem);letter-spacing:-.045em;margin:0 0 .5rem}"
    "p{color:#b3cae6;font-size:1.075rem;line-height:1.55;margin:0 0 .65rem}"
    "</style><main><h1>Arcway Web</h1>"
    "<p>Enter a game address or search in the bar above.</p>"
    "<p>With a controller, press A / Cross on Address to type. Tap Menu / Options to play and hold it to bring back browser controls.</p>"
    "<p>Tap View / Share to use the controller as the desktop mouse.</p></main></html>";
