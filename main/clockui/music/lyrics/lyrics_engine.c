#include "lyrics_engine.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define LYRICS_MAX_LRC_BYTES (2 * 1024 * 1024)
#define LYRICS_MAX_TAGS_PER_LINE 16

static char *dup_range(const char *s, size_t len)
{
    char *out = (char *)malloc(len + 1);
    if(out == NULL) {
        return NULL;
    }
    if(len > 0) {
        memcpy(out, s, len);
    }
    out[len] = '\0';
    return out;
}

static char *trim_dup(const char *s, size_t len)
{
    while(len > 0 && (s[0] == ' ' || s[0] == '\t' || s[0] == '\r')) {
        s++;
        len--;
    }
    while(len > 0 && (s[len - 1] == ' ' || s[len - 1] == '\t' || s[len - 1] == '\r')) {
        len--;
    }
    return dup_range(s, len);
}

static bool parse_time_tag(const char *s, size_t len, uint32_t *out_ms)
{
    size_t i = 0;
    uint32_t minutes = 0;
    uint32_t seconds = 0;
    uint32_t frac = 0;
    uint32_t frac_digits = 0;
    bool has_digit = false;

    while(i < len && isdigit((unsigned char)s[i])) {
        minutes = minutes * 10 + (uint32_t)(s[i] - '0');
        i++;
        has_digit = true;
    }
    if(!has_digit || i >= len || s[i] != ':') {
        return false;
    }
    i++;

    has_digit = false;
    while(i < len && isdigit((unsigned char)s[i])) {
        seconds = seconds * 10 + (uint32_t)(s[i] - '0');
        i++;
        has_digit = true;
    }
    if(!has_digit) {
        return false;
    }

    if(i < len && (s[i] == '.' || s[i] == ':')) {
        i++;
        while(i < len && isdigit((unsigned char)s[i]) && frac_digits < 3) {
            frac = frac * 10 + (uint32_t)(s[i] - '0');
            frac_digits++;
            i++;
        }
    }
    while(frac_digits < 3) {
        frac *= 10;
        frac_digits++;
    }

    *out_ms = minutes * 60000u + seconds * 1000u + frac;
    return true;
}

static esp_err_t append_line(lyrics_line_t **arr, size_t *count, size_t *cap,
                             uint32_t start_ms, const char *text)
{
    if(*count == *cap) {
        size_t new_cap = (*cap == 0) ? 16 : (*cap * 2);
        lyrics_line_t *new_arr = (lyrics_line_t *)realloc(*arr, new_cap * sizeof(lyrics_line_t));
        if(new_arr == NULL) {
            return ESP_ERR_NO_MEM;
        }
        *arr = new_arr;
        *cap = new_cap;
    }

    char *copy = dup_range(text, strlen(text));
    if(copy == NULL) {
        return ESP_ERR_NO_MEM;
    }

    (*arr)[*count].start_ms = start_ms;
    (*arr)[*count].end_ms = start_ms;
    (*arr)[*count].order = 0;
    (*arr)[*count].text = copy;
    (*arr)[*count].translation = NULL;
    (*count)++;
    return ESP_OK;
}

static int cmp_line_start(const void *a, const void *b)
{
    const lyrics_line_t *la = (const lyrics_line_t *)a;
    const lyrics_line_t *lb = (const lyrics_line_t *)b;
    if(la->start_ms < lb->start_ms) {
        return -1;
    }
    if(la->start_ms > lb->start_ms) {
        return 1;
    }
    if(la->order < lb->order) {
        return -1;
    }
    if(la->order > lb->order) {
        return 1;
    }
    return 0;
}

void lyrics_doc_init(lyrics_doc_t *doc)
{
    if(doc != NULL) {
        memset(doc, 0, sizeof(*doc));
    }
}

void lyrics_doc_free(lyrics_doc_t *doc)
{
    if(doc == NULL) {
        return;
    }
    for(size_t i = 0; i < doc->count; i++) {
        free(doc->lines[i].text);
        free(doc->lines[i].translation);
    }
    free(doc->lines);
    memset(doc, 0, sizeof(*doc));
}

esp_err_t lyrics_doc_parse(lyrics_doc_t *doc, const char *lrc_utf8)
{
    if(doc == NULL || lrc_utf8 == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    lyrics_doc_free(doc);

    const char *p = lrc_utf8;
    if((unsigned char)p[0] == 0xEF && (unsigned char)p[1] == 0xBB && (unsigned char)p[2] == 0xBF) {
        p += 3;
    }

    lyrics_line_t *arr = NULL;
    size_t count = 0;
    size_t cap = 0;
    int32_t offset_ms = 0;

    while(*p != '\0') {
        const char *eol = strchr(p, '\n');
        if(eol == NULL) {
            eol = p + strlen(p);
        }

        const char *q = p;
        uint32_t times[LYRICS_MAX_TAGS_PER_LINE];
        int time_count = 0;

        while(q < eol && *q == '[') {
            const char *close = (const char *)memchr(q + 1, ']', (size_t)(eol - q - 1));
            if(close == NULL) {
                break;
            }

            size_t tag_len = (size_t)(close - q - 1);
            uint32_t t_ms = 0;
            if(parse_time_tag(q + 1, tag_len, &t_ms)) {
                if(time_count < LYRICS_MAX_TAGS_PER_LINE) {
                    times[time_count++] = t_ms;
                }
            }
            else {
                const char *colon = (const char *)memchr(q + 1, ':', tag_len);
                if(colon != NULL) {
                    const char *name = q + 1;
                    size_t name_len = (size_t)(colon - name);
                    const char *value = colon + 1;
                    size_t value_len = (size_t)(close - value);

                    if(name_len == 6 && memcmp(name, "offset", 6) == 0) {
                        char tmp[32];
                        size_t n = value_len < sizeof(tmp) - 1 ? value_len : sizeof(tmp) - 1;
                        memcpy(tmp, value, n);
                        tmp[n] = '\0';
                        offset_ms = (int32_t)strtol(tmp, NULL, 10);
                    }
                }
            }
            q = close + 1;
        }

        char *text = trim_dup(q, (size_t)(eol - q));
        if(text == NULL) {
            lyrics_doc_free(doc);
            return ESP_ERR_NO_MEM;
        }

        for(int i = 0; i < time_count; i++) {
            esp_err_t err = append_line(&arr, &count, &cap, times[i], text);
            if(err != ESP_OK) {
                free(text);
                for(size_t k = 0; k < count; k++) {
                    free(arr[k].text);
                }
                free(arr);
                lyrics_doc_free(doc);
                return err;
            }
        }
        free(text);

        p = (*eol == '\n') ? eol + 1 : eol;
    }

    if(count == 0) {
        free(arr);
        lyrics_doc_free(doc);
        return ESP_ERR_NOT_FOUND;
    }

    for(size_t i = 0; i < count; i++) {
        int64_t start = (int64_t)arr[i].start_ms + offset_ms;
        arr[i].start_ms = (start < 0) ? 0 : (uint32_t)start;
        arr[i].order = (uint32_t)i;
        arr[i].translation = NULL;
    }

    qsort(arr, count, sizeof(lyrics_line_t), cmp_line_start);

    size_t merged = 0;
    for(size_t r = 0; r < count;) {
        size_t e = r + 1;
        while(e < count && arr[e].start_ms == arr[r].start_ms) {
            e++;
        }

        if(merged != r) {
            arr[merged] = arr[r];
        }
        arr[merged].translation = NULL;

        for(size_t k = r + 1; k < e; k++) {
            char *extra = arr[k].text;
            arr[k].text = NULL;
            if(extra == NULL) {
                continue;
            }
            if(arr[merged].translation == NULL) {
                arr[merged].translation = extra;
            }
            else {
                size_t a = strlen(arr[merged].translation);
                size_t b = strlen(extra);
                char *both = (char *)malloc(a + 1 + b + 1);
                if(both != NULL) {
                    memcpy(both, arr[merged].translation, a);
                    both[a] = ' ';
                    memcpy(both + a + 1, extra, b + 1);
                    free(arr[merged].translation);
                    arr[merged].translation = both;
                }
                free(extra);
            }
        }

        merged++;
        r = e;
    }
    count = merged;

    for(size_t i = 0; i < count; i++) {
        if(i + 1 < count && arr[i + 1].start_ms > arr[i].start_ms) {
            arr[i].end_ms = arr[i + 1].start_ms;
        }
        else {
            arr[i].end_ms = arr[i].start_ms + 5000;
        }
    }

    doc->lines = arr;
    doc->count = count;
    return ESP_OK;
}

esp_err_t lyrics_doc_from_plain_text(lyrics_doc_t *doc, const char *text, uint32_t line_ms)
{
    if(doc == NULL || text == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if(line_ms == 0) {
        line_ms = 5000;
    }

    lyrics_doc_free(doc);

    const char *p = text;
    if((unsigned char)p[0] == 0xEF && (unsigned char)p[1] == 0xBB && (unsigned char)p[2] == 0xBF) {
        p += 3;
    }

    lyrics_line_t *arr = NULL;
    size_t count = 0;
    size_t cap = 0;

    while(*p != '\0') {
        const char *eol = strchr(p, '\n');
        if(eol == NULL) {
            eol = p + strlen(p);
        }

        char *line = trim_dup(p, (size_t)(eol - p));
        if(line == NULL) {
            for(size_t i = 0; i < count; i++) {
                free(arr[i].text);
            }
            free(arr);
            return ESP_ERR_NO_MEM;
        }

        if(line[0] != '\0') {
            uint32_t start = (uint32_t)((uint64_t)count * line_ms);
            esp_err_t err = append_line(&arr, &count, &cap, start, line);
            if(err != ESP_OK) {
                free(line);
                for(size_t i = 0; i < count; i++) {
                    free(arr[i].text);
                }
                free(arr);
                return err;
            }
        }
        free(line);

        p = (*eol == '\n') ? eol + 1 : eol;
    }

    if(count == 0) {
        free(arr);
        return ESP_ERR_NOT_FOUND;
    }

    for(size_t i = 0; i < count; i++) {
        uint32_t end = (i + 1 < count) ? arr[i + 1].start_ms : (arr[i].start_ms + line_ms);
        arr[i].end_ms = (end > arr[i].start_ms) ? end : (arr[i].start_ms + line_ms);
    }

    doc->lines = arr;
    doc->count = count;
    //doc->duration_ms = doc->lines[count - 1].end_ms;
    return ESP_OK;
}

esp_err_t lyrics_doc_load_file(lyrics_doc_t *doc, const char *path)
{
    if(doc == NULL || path == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    FILE *fp = fopen(path, "rb");
    if(fp == NULL) {
        return ESP_ERR_NOT_FOUND;
    }

    if(fseek(fp, 0, SEEK_END) != 0) {
        fclose(fp);
        return ESP_FAIL;
    }
    long size = ftell(fp);
    if(size <= 0 || size > LYRICS_MAX_LRC_BYTES) {
        fclose(fp);
        return ESP_ERR_INVALID_SIZE;
    }
    if(fseek(fp, 0, SEEK_SET) != 0) {
        fclose(fp);
        return ESP_FAIL;
    }

    char *buf = (char *)malloc((size_t)size + 1);
    if(buf == NULL) {
        fclose(fp);
        return ESP_ERR_NO_MEM;
    }

    size_t rd = fread(buf, 1, (size_t)size, fp);
    fclose(fp);
    if(rd != (size_t)size) {
        free(buf);
        return ESP_FAIL;
    }
    buf[size] = '\0';

    esp_err_t err = lyrics_doc_parse(doc, buf);
    free(buf);
    return err;
}

int lyrics_line_at(const lyrics_doc_t *doc, uint32_t t_ms)
{
    if(doc == NULL || doc->count == 0) {
        return -1;
    }
    if(t_ms < doc->lines[0].start_ms) {
        return -1;
    }

    size_t lo = 0;
    size_t hi = doc->count - 1;
    size_t found = 0;
    while(lo <= hi) {
        size_t mid = lo + (hi - lo) / 2;
        if(doc->lines[mid].start_ms <= t_ms) {
            found = mid;
            lo = mid + 1;
        }
        else {
            if(mid == 0) {
                break;
            }
            hi = mid - 1;
        }
    }
    return (int)found;
}

uint32_t lyrics_line_progress(const lyrics_doc_t *doc, int index, uint32_t t_ms)
{
    if(doc == NULL || index < 0 || (size_t)index >= doc->count) {
        return 0;
    }

    const lyrics_line_t *line = &doc->lines[index];
    if(t_ms <= line->start_ms) {
        return 0;
    }
    if(t_ms >= line->end_ms) {
        return 1000;
    }

    uint32_t span = line->end_ms - line->start_ms;
    if(span == 0) {
        return 1000;
    }
    return (uint32_t)(((uint64_t)(t_ms - line->start_ms) * 1000u) / span);
}
