// SPDX-License-Identifier: MIT
// Runs yue2.cpp's own LM and NAR graph code (qwen3-lm.h, nar.h) on ggml-hexagon with the fake DSP of fake_dsp.c, so the
// opbatches are the ones the app sends. The model is a synthetic GGUF (make_gguf.py): the real shapes, zero weights.
// CAPTURE_MORE=1: afterwards also a NAR of two takes, a decode step on the same KV cache (the next song) and the NAR again.
// Usage: capture_graphs <gguf> <max_seq> <prompt tokens> <decode steps> <latent frames>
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
    std::vector<float> logits((size_t) rows);
    puts("PHASE prefill"); fflush(stdout);
    qw3lm_forward(&lm, &kv, ids.data(), prompt, 0, logits.data(), 0, rows);
    puts("PHASE decode"); fflush(stdout);
    for (int i = 0; i < steps; i++) {
        const int id = 1, set = 0;
        qw3lm_forward_batch(&lm, &kv, &id, &set, 1, logits.data(), 0, rows);
    }
    const int ar_len = kv.pos[0];
    qw3lm_free(&lm);
    if (T_lat > 0) {
        static Yue2NAR nar;
        if (!nar_load(&nar, argv[1], {})) return 1;
        puts("PHASE nar"); fflush(stdout);
        std::vector<float> x((size_t) nar.latent_dim * T_lat, 0.0f), v(x.size());
        for (int i = 0; i < 2; i++)
            if (!nar_velocity(&nar, &kv, x.data(), T_lat, 1, ar_len, 0, 0.0f, v.data())) return 1;
        const char * more = getenv("CAPTURE_MORE");
        if (more && *more == '1') {
            std::vector<float> x2(2 * x.size(), 0.0f), v2(x2.size());
            puts("PHASE nar_two_takes"); fflush(stdout);
            for (int i = 0; i < 2; i++)
                if (!nar_velocity(&nar, &kv, x2.data(), T_lat, 2, ar_len, 0, 0.0f, v2.data())) return 1;
            nar_free(&nar);
            static Qwen3LM lm2;
            if (!qw3lm_load(&lm2, argv[1], {})) return 1;
            puts("PHASE decode_after_nar"); fflush(stdout);
            for (int i = 0; i < 2; i++) { const int id = 1, set = 0; qw3lm_forward_batch(&lm2, &kv, &id, &set, 1, logits.data(), 0, rows); }
            qw3lm_free(&lm2);
            static Yue2NAR nar2;
            if (!nar_load(&nar2, argv[1], {})) return 1;
            puts("PHASE nar_again"); fflush(stdout);
            for (int i = 0; i < 2; i++)
                if (!nar_velocity(&nar2, &kv, x.data(), T_lat, 1, kv.pos[0], 0, 0.0f, v.data())) return 1;
            nar_free(&nar2);
        } else nar_free(&nar);
    }
    qw3lm_kv_free(&kv);
    puts("PHASE done");
    return 0;
}
