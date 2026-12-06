/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "osc.h"

typedef struct Cursor {
    const char *text;
    size_t n;
    size_t i;
} Cursor;

static void skip(Cursor *cur) {
    const char *text = cur->text;
    size_t n = cur->n;
    size_t i = cur->i;
    while (i < n) {
        char ch = text[i];
        if (ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n') {
            i++;
            continue;
        }
        if (ch == '/' && i + 1 < n && text[i + 1] == '/') {
            i += 2;
            while (i < n && text[i] != '\n' && text[i] != '\r') {
                i++;
            }
            continue;
        }
        break;
    }
    cur->i = i;
}

static char *read_key(Cursor *cur) {
    size_t start = cur->i;
    size_t i = start;
    const char *text = cur->text;
    while (i < cur->n) {
        char ch = text[i];
        if (ch == '=' || ch == '{' || ch == '}' || ch == '\r' || ch == '\n') {
            break;
        }
        if (ch == '/' && i + 1 < cur->n && text[i + 1] == '/') {
            break;
        }
        i++;
    }
    cur->i = i;
    while (start < i && isspace((unsigned char)text[start])) {
        start++;
    }
    while (i > start && isspace((unsigned char)text[i - 1])) {
        i--;
    }
    if (i <= start) {
        return 0;
    }
    {
        size_t len = i - start;
        char *key = xmalloc(len + 1);
        memcpy(key, text + start, len);
        key[len] = 0;
        return key;
    }
}

static char *read_value(Cursor *cur) {
    skip(cur);
    if (cur->i < cur->n && cur->text[cur->i] == '"') {
        size_t start;
        cur->i++;
        start = cur->i;
        while (cur->i < cur->n && cur->text[cur->i] != '"') {
            cur->i++;
        }
        {
            size_t len = cur->i - start;
            char *value = xmalloc(len + 1);
            memcpy(value, cur->text + start, len);
            value[len] = 0;
            if (cur->i < cur->n && cur->text[cur->i] == '"') {
                cur->i++;
            }
            return value;
        }
    }
    {
        size_t start = cur->i;
        while (cur->i < cur->n && cur->text[cur->i] != '\n' && cur->text[cur->i] != '\r') {
            if (cur->text[cur->i] == '/' && cur->i + 1 < cur->n && cur->text[cur->i + 1] == '/') {
                break;
            }
            cur->i++;
        }
        while (cur->i > start && isspace((unsigned char)cur->text[cur->i - 1])) {
            cur->i--;
        }
        {
            size_t len = cur->i - start;
            char *value = xmalloc(len + 1);
            memcpy(value, cur->text + start, len);
            value[len] = 0;
            return value;
        }
    }
}

static OscNode *parse_node(Cursor *cur);

static OscNode *parse_list(Cursor *cur) {
    OscNode *head = 0;
    OscNode *tail = 0;
    for (;;) {
        OscNode *node;
        skip(cur);
        if (cur->i >= cur->n || cur->text[cur->i] == '}') {
            break;
        }
        node = parse_node(cur);
        if (!node) {
            break;
        }
        if (!head) {
            head = tail = node;
        } else {
            tail->next = node;
            tail = node;
        }
    }
    return head;
}

static OscNode *parse_node(Cursor *cur) {
    OscNode *node = xmalloc(sizeof(*node));
    memset(node, 0, sizeof(*node));
    node->key = read_key(cur);
    if (!node->key) {
        free(node);
        return 0;
    }
    skip(cur);
    if (cur->i < cur->n && cur->text[cur->i] == '=') {
        cur->i++;
        node->value = read_value(cur);
        skip(cur);
    }
    if (cur->i < cur->n && cur->text[cur->i] == '{') {
        cur->i++;
        node->child = parse_list(cur);
        skip(cur);
        if (cur->i < cur->n && cur->text[cur->i] == '}') {
            cur->i++;
        }
    }
    return node;
}

OscNode *osc_parse(const char *text) {
    Cursor cur;
    cur.text = text;
    cur.n = strlen(text);
    cur.i = 0;
    return parse_list(&cur);
}

void osc_free(OscNode *node) {
    while (node) {
        OscNode *next = node->next;
        osc_free(node->child);
        free(node->key);
        free(node->value);
        free(node);
        node = next;
    }
}

const OscNode *osc_child(const OscNode *node, const char *key) {
    const OscNode *child;
    if (!node) {
        return 0;
    }
    for (child = node->child; child; child = child->next) {
        if (str_eq(child->key, key)) {
            return child;
        }
    }
    return 0;
}

const char *osc_prop(const OscNode *node, const char *key) {
    const OscNode *child;
    if (!node) {
        return 0;
    }
    for (child = node->child; child; child = child->next) {
        if (str_eq(child->key, key) && child->value && !child->child) {
            return child->value;
        }
    }
    return 0;
}

int osc_tuple(const char *value, int *out, int max_out) {
    const char *p;
    int count = 0;
    if (!value) {
        return 0;
    }
    p = value;
    while (*p && count < max_out) {
        char *end = 0;
        double number;
        while (*p && (*p == '(' || *p == ',' || isspace((unsigned char)*p))) {
            p++;
        }
        if (*p == 0 || *p == ')') {
            break;
        }
        number = strtod(p, &end);
        if (end == p) {
            break;
        }
        out[count++] = (int)number;
        p = end;
    }
    return count;
}
