#include <stddef.h>
#include <stdint.h>

const char *str_lib_id = "libstr.efl v1.0 (PIC EF+ef_ shared library)";

void str_upper(char *s) {
    if (!s) return;
    while (*s) {
        if (*s >= 'a' && *s <= 'z')
            *s = (char)(*s - 32);
        s++;
    }
}

void str_lower(char *s) {
    if (!s) return;
    while (*s) {
        if (*s >= 'A' && *s <= 'Z')
            *s = (char)(*s + 32);
        s++;
    }
}

void str_reverse(char *s) {
    if (!s) return;
    size_t len = 0;
    while (s[len]) len++;
    for (size_t i = 0; i < len / 2u; i++) {
        char tmp = s[i];
        s[i] = s[len - 1u - i];
        s[len - 1u - i] = tmp;
    }
}

uint32_t str_hash32(const char *s) {
    uint32_t h = 2166136261u;
    if (!s) return h;
    while (*s) {
        h ^= (uint8_t)*s++;
        h *= 16777619u;
    }
    return h;
}

int str_count_words(const char *s) {
    if (!s) return 0;
    int words = 0;
    int in_word = 0;
    while (*s) {
        if (*s == ' ' || *s == '\t' || *s == '\n') {
            in_word = 0;
        } else if (!in_word) {
            in_word = 1;
            words++;
        }
        s++;
    }
    return words;
}

const char *str_get_id(void) {
    return str_lib_id;
}
