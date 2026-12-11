#include "jev_engine.h"
#include "jev_weights.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define JEV_MAX_CUSTOM 16
typedef struct {
    char intent[40];
    char cmd[32];
} jev_custom_rule_t;

static jev_custom_rule_t s_custom_rules[JEV_MAX_CUSTOM];
static int  s_custom_count = 0;
static bool s_custom_loaded = false;

static size_t normalize_query(const char *src, char *dst, size_t max_len);

void jev_load_custom_rules(void)
{
    s_custom_loaded = true;
    FILE *fp = fopen("/sd/jev_custom.txt", "r");
    if (!fp) return;
    char line[96];
    while (fgets(line, sizeof(line), fp) && s_custom_count < JEV_MAX_CUSTOM) {
        char *nl = strpbrk(line, "\r\n");
        if (nl) *nl = '\0';
        char *eq = strchr(line, '=');
        if (!eq || eq == line || !eq[1]) continue;
        *eq = '\0';
        char norm[40];
        if (normalize_query(line, norm, sizeof(norm)) > 0) {
            snprintf(s_custom_rules[s_custom_count].intent, sizeof(s_custom_rules[0].intent), "%s", norm);
            snprintf(s_custom_rules[s_custom_count].cmd, sizeof(s_custom_rules[0].cmd), "%.31s", eq + 1);
            s_custom_count++;
        }
    }
    fclose(fp);
}

bool jev_add_custom_rule(const char *intent, const char *cmd)
{
    if (!intent || !intent[0] || !cmd || !cmd[0]) return false;
    if (!s_custom_loaded) jev_load_custom_rules();
    char norm[40];
    if (normalize_query(intent, norm, sizeof(norm)) == 0) return false;

    int slot = -1;
    for (int i = 0; i < s_custom_count; i++) {
        if (strcmp(s_custom_rules[i].intent, norm) == 0) { slot = i; break; }
    }
    if (slot < 0) {
        if (s_custom_count >= JEV_MAX_CUSTOM) slot = JEV_MAX_CUSTOM - 1;
        else slot = s_custom_count++;
    }
    snprintf(s_custom_rules[slot].intent, sizeof(s_custom_rules[0].intent), "%s", norm);
    snprintf(s_custom_rules[slot].cmd, sizeof(s_custom_rules[0].cmd), "%.31s", cmd);

    FILE *fp = fopen("/sd/jev_custom.txt", "a");
    if (fp) {
        fprintf(fp, "%s=%s\n", norm, s_custom_rules[slot].cmd);
        fclose(fp);
    }
    return true;
}

static uint32_t fnv1a_32(const uint8_t *data, size_t len)
{
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < len; i++) {
        h ^= data[i];
        h *= 16777619u;
    }
    return h;
}

static size_t normalize_query(const char *src, char *dst, size_t max_len)
{
    size_t n = 0;
    int prev_sp = 1;
    for (size_t i = 0; src[i] != '\0' && n + 1 < max_len; i++) {
        unsigned char c = (unsigned char)src[i];
        if (c >= 'A' && c <= 'Z') c = (unsigned char)(c - 'A' + 'a');
        int keep = ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
                    c == '/' || c == '.' || c == '-' || c == '_' ||
                    c == '+' || c == '?');
        if (keep) {
            dst[n++] = (char)c;
            prev_sp = 0;
        } else if (!prev_sp) {
            dst[n++] = ' ';
            prev_sp = 1;
        }
    }
    while (n > 0 && dst[n - 1] == ' ') n--;
    dst[n] = '\0';
    return n;
}

int jev_decide(jev_domain_t domain, const char *query,
               jev_choice_t *out_choices, int top_k)
{
    if (!query || !out_choices || top_k <= 0) return 0;
    if (!s_custom_loaded) jev_load_custom_rules();

    char norm[128];
    size_t n = normalize_query(query, norm, sizeof(norm));
    if (n == 0) return 0;

    /* 0. Check user-taught custom macros first (100% priority) */
    for (int i = 0; i < s_custom_count; i++) {
        if (strcmp(norm, s_custom_rules[i].intent) == 0 ||
            strstr(norm, s_custom_rules[i].intent) != NULL) {
            out_choices[0].index = -1;
            out_choices[0].cmd   = s_custom_rules[i].cmd;
            out_choices[0].desc  = "Custom user macro";
            out_choices[0].prob  = 1.0f;
            return 1;
        }
    }

    /* 1. Extract sparse char-3gram + word-unigram features (static scratch, ~0 stack) */
    static float    feats[JEV_D_IN];
    static uint16_t nz_idx[JEV_D_IN];
    static uint8_t  nz_val[JEV_D_IN];
    memset(feats, 0, sizeof(feats));

    /* Word unigrams (weight 2.0) */
    size_t pos = 0;
    while (pos < n) {
        while (pos < n && norm[pos] == ' ') pos++;
        size_t start = pos;
        while (pos < n && norm[pos] != ' ') pos++;
        size_t wlen = pos - start;
        if (wlen > 0 && wlen < 60) {
            uint8_t buf[64];
            buf[0] = 'w';
            buf[1] = ':';
            memcpy(buf + 2, norm + start, wlen);
            uint32_t idx = fnv1a_32(buf, wlen + 2) & (JEV_D_IN - 1);
            feats[idx] += 2.0f;
        }
    }

    /* Character trigrams on "^norm$" (weight 1.0) */
    char padded[132];
    padded[0] = '^';
    memcpy(padded + 1, norm, n);
    padded[n + 1] = '$';
    size_t plen = n + 2;
    for (size_t i = 0; i + 2 < plen; i++) {
        uint32_t idx = fnv1a_32((const uint8_t *)(padded + i), 3) & (JEV_D_IN - 1);
        feats[idx] += 1.0f;
    }

    /* L2 normalize & quantize to Q7 (0..127), tracking non-zero indices */
    float norm2 = 0.0f;
    for (int i = 0; i < JEV_D_IN; i++) norm2 += feats[i] * feats[i];
    if (norm2 < 1e-8f) return 0;
    float inv_norm = 127.0f / sqrtf(norm2);

    int nz_cnt = 0;
    for (int i = 0; i < JEV_D_IN; i++) {
        if (feats[i] > 0.0f) {
            int q = (int)(feats[i] * inv_norm + 0.5f);
            if (q > 127) q = 127;
            if (q > 0) {
                nz_idx[nz_cnt] = (uint16_t)i;
                nz_val[nz_cnt] = (uint8_t)q;
                nz_cnt++;
            }
        }
    }

    /* 2. Hidden layer: sparse INT8 MAC + ReLU */
    float hidden[JEV_D_HID];
    const float w1_factor = JEV_W1_SCALE / 127.0f;
    for (int j = 0; j < JEV_D_HID; j++) {
        int32_t acc = 0;
        const int8_t *row = JEV_W1[j];
        for (int k = 0; k < nz_cnt; k++) {
            acc += (int32_t)row[nz_idx[k]] * (int32_t)nz_val[k];
        }
        float v = (float)acc * w1_factor + JEV_B1[j];
        hidden[j] = (v > 0.0f) ? v : 0.0f;
    }

    /* 3. Domain slice logits + softmax */
    int ds = 0, dl = JEV_NUM_DOS;
    if (domain == JEV_DOMAIN_LINUX) {
        ds = JEV_NUM_DOS;
        dl = JEV_NUM_LNX;
    } else if (domain == JEV_DOMAIN_OS_ROUTE) {
        ds = JEV_NUM_DOS + JEV_NUM_LNX;
        dl = JEV_NUM_OS;
    } else if (domain == JEV_DOMAIN_AUTO) {
        ds = 0;
        dl = JEV_NUM_DOS + JEV_NUM_LNX;
    }

    float logits[JEV_NUM_OUT];
    float max_l = -1e30f;
    for (int k = 0; k < dl; k++) {
        int o = ds + k;
        float acc = JEV_B2[o];
        const int8_t *row = JEV_W2[o];
        for (int j = 0; j < JEV_D_HID; j++) {
            if (hidden[j] > 0.0f) {
                acc += ((float)row[j] * JEV_W2_SCALE) * hidden[j];
            }
        }
        logits[k] = acc;
        if (acc > max_l) max_l = acc;
    }

    float probs[JEV_NUM_OUT];
    float sum_e = 0.0f;
    for (int k = 0; k < dl; k++) {
        probs[k] = expf(logits[k] - max_l);
        sum_e += probs[k];
    }
    float inv_sum = (sum_e > 0.0f) ? (1.0f / sum_e) : 0.0f;
    for (int k = 0; k < dl; k++) probs[k] *= inv_sum;

    /* 4. Select top_k choices */
    int want = (top_k < dl) ? top_k : dl;
    uint8_t used[JEV_NUM_OUT];
    memset(used, 0, sizeof(used));
    for (int t = 0; t < want; t++) {
        int best = -1;
        float best_p = -1.0f;
        for (int k = 0; k < dl; k++) {
            if (!used[k] && probs[k] > best_p) {
                best_p = probs[k];
                best = k;
            }
        }
        if (best < 0) break;
        used[best] = 1;
        int o = ds + best;
        out_choices[t].index = best;
        out_choices[t].cmd   = JEV_LABELS[o].cmd;
        out_choices[t].desc  = JEV_LABELS[o].desc;
        out_choices[t].prob  = best_p;
    }
    return want;
}

size_t jev_model_flash_bytes(void)
{
    return sizeof(JEV_W1) + sizeof(JEV_B1) + sizeof(JEV_W2) + sizeof(JEV_B2);
}
