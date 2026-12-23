// SPDX-License-Identifier: MIT
// Real-graph capture test for previously uncovered KV lifecycles:
//   - 1 KV set prefill + decode
//   - reallocation from 1 -> 2 KV sets (qw3lm_kv_sets)
//   - 2-set CFG batched decode (qw3lm_forward_batch with N=2)
//   - qw3lm_kv_copy (set 0 -> set 1) and qw3lm_kv_trim
//   - NAR velocity over set 0 and set 1
// Usage: capture_graphs_review <gguf> <max_seq> <prompt tokens> <decode steps> <latent frames>
#include "nar.h"

int main(int argc, char ** argv) {
    if (argc != 6) return 2;
    const int S = atoi(argv[2]), prompt = atoi(argv[3]), steps = atoi(argv[4]), T_lat = atoi(argv[5]);
    if (!backend_set_device("HTP0")) return 1;
    static Qwen3LM lm;
    if (!qw3lm_load(&lm, argv[1], {})) return 1;
    Qwen3LMConfig cfg = lm.cfg;
    cfg.max_seq_len   = S;
    static Qw3lmKvCache kv;
    qw3lm_kv_init(&kv, cfg, lm.backend);
    if (!qw3lm_kv_sets(&kv, 1)) return 1;
    const int          rows = 64;
    std::vector<int>   ids((size_t) prompt, 1);
    std::vector<float> logits((size_t) rows * 2);

    puts("PHASE prefill_1set"); fflush(stdout);
    qw3lm_forward(&lm, &kv, ids.data(), prompt, 0, logits.data(), 0, rows);

    puts("PHASE decode_1set"); fflush(stdout);
    for (int i = 0; i < steps; i++) {
        const int id = 1, set = 0;
        qw3lm_forward_batch(&lm, &kv, &id, &set, 1, logits.data(), 0, rows);
    }

    puts("PHASE realloc_2sets"); fflush(stdout);
    if (!qw3lm_kv_sets(&kv, 2)) return 1;
    qw3lm_forward(&lm, &kv, ids.data(), prompt, 0, logits.data(), 0, rows);
    qw3lm_kv_copy(&kv, 0, 1);

    puts("PHASE decode_2sets_cfg"); fflush(stdout);
    for (int i = 0; i < steps; i++) {
        const int ids2[2]  = { 1, 2 };
        const int sets2[2] = { 0, 1 };
        qw3lm_forward_batch(&lm, &kv, ids2, sets2, 2, logits.data(), 0, rows);
    }

    puts("PHASE trim_and_decode_2sets"); fflush(stdout);
    qw3lm_kv_trim(&kv, 0, 16);
    qw3lm_kv_trim(&kv, 1, 16);
    for (int i = 0; i < 2; i++) {
        const int ids2[2]  = { 3, 4 };
        const int sets2[2] = { 0, 1 };
        qw3lm_forward_batch(&lm, &kv, ids2, sets2, 2, logits.data(), 0, rows);
    }

    const int ar_len = kv.pos[0];
    qw3lm_free(&lm);
    if (T_lat > 0) {
        static Yue2NAR nar;
        if (!nar_load(&nar, argv[1], {})) return 1;
        puts("PHASE nar_set0"); fflush(stdout);
        std::vector<float> x((size_t) nar.latent_dim * T_lat, 0.0f), v(x.size());
        if (!nar_velocity(&nar, &kv, x.data(), T_lat, 1, ar_len, 0, 0.0f, v.data())) return 1;
        puts("PHASE nar_set1"); fflush(stdout);
        if (!nar_velocity(&nar, &kv, x.data(), T_lat, 1, ar_len, 1, 0.0f, v.data())) return 1;
        nar_free(&nar);
    }
    qw3lm_kv_free(&kv);
    puts("PHASE done");
    return 0;
}
