# SPDX-License-Identifier: MIT
"""Writes a synthetic YuE2-shaped GGUF: every tensor is zero, the file is sparse where the file system allows it.
Usage: make_gguf.py <out> [layers hidden ffn vocab [seed]]   (defaults: the 3B model's 28 2048 6144 184704)
With a seed the weights are pseudo-random (the same for the same seed) instead of zero, scaled so that activations stay
near 1: numbers, not music. For tests that compare results (diag/)."""
import json, random, struct, sys
out = sys.argv[1]
L, H, F, V = map(int, sys.argv[2:6]) if len(sys.argv) > 2 else (28, 2048, 6144, 184704)
seed = int(sys.argv[6]) if len(sys.argv) > 6 else None
D, NH, NKV, LAT = 128, 16, 8, 64
F32, Q8 = 0, 8
T = []
def q(n, a, b): T.append((n, Q8, (a, b)))
def f(n, *d): T.append((n, F32, d))
q("model.embed_tokens.weight", H, V); q("lm_head.weight", H, V); f("model.norm.weight", H)
for i in range(L):
    p = f"model.layers.{i}."
    for a, m, n1, n2 in (("self_attn", "mlp", "input_layernorm", "post_attention_layernorm"),
                         ("nar_self_attn", "nar_mlp", "nar_input_layernorm", "nar_pre_mlp_layernorm")):
        f(p + n1 + ".weight", H); f(p + n2 + ".weight", H)
        q(p + a + ".q_proj.weight", H, NH * D); q(p + a + ".k_proj.weight", H, NKV * D); q(p + a + ".v_proj.weight", H, NKV * D)
        q(p + a + ".o_proj.weight", NH * D, H); f(p + a + ".q_norm.weight", D); f(p + a + ".k_norm.weight", D)
        q(p + m + ".gate_proj.weight", H, F); q(p + m + ".up_proj.weight", H, F); q(p + m + ".down_proj.weight", F, H)
q("vae2llm.weight", LAT, H); f("vae2llm.bias", H); q("llm2vae.weight", H, LAT); f("llm2vae.bias", LAT)
q("time_embedder.mlp.0.weight", 256, H); f("time_embedder.mlp.0.bias", H)
q("time_embedder.mlp.2.weight", H, H); f("time_embedder.mlp.2.bias", H)

cfg = json.dumps(dict(vocab_size=V, hidden_size=H, intermediate_size=F, num_attention_heads=NH, num_key_value_heads=NKV,
                      head_dim=D, num_hidden_layers=L, rope_theta=1000000.0, rms_norm_eps=1e-6, tie_word_embeddings=False,
                      latent_dim=LAT, timestep_shift=1.0))
s = lambda x: struct.pack("<Q", len(x.encode())) + x.encode()
kv = [("general.architecture", "yue2"), ("yue2.config_json", cfg)]
h = b"GGUF" + struct.pack("<IQQ", 3, len(T), len(kv)) + b"".join(s(k) + struct.pack("<I", 8) + s(v) for k, v in kv)
off = 0
for n, t, d in T:
    h += s(n) + struct.pack("<I", len(d)) + b"".join(struct.pack("<Q", x) for x in d) + struct.pack("<IQ", t, off)
    cnt = d[0] * (d[1] if len(d) > 1 else 1)
    off += ((cnt // 32 * 34 if t == Q8 else cnt * 4) + 31) // 32 * 32
h += b"\0" * (-len(h) % 32)
with open(out, "wb") as fo:
    fo.write(h)
    if seed is not None:
        rnd = random.Random(seed)
        no128 = bytes([129 if i == 128 else i for i in range(256)])  # Q8_0 holds -127..127
        for n, t, d in T:
            cnt = d[0] * (d[1] if len(d) > 1 else 1)
            if t == Q8:
                b = cnt // 32
                a = bytearray(b * 34)
                sc = struct.pack("<e", 1 / (73.3 * d[0] ** 0.5))  # rows of unit length: 73.3 = rms of the bytes
                a[0::34] = sc[:1] * b
                a[1::34] = sc[1:] * b
                for j in range(32):
                    a[2 + j::34] = rnd.randbytes(b).translate(no128)
            else:
                lo, hi = (0.75, 1.25) if n.endswith("norm.weight") else (-0.05, 0.05)
                a = struct.pack(f"<{cnt}f", *(rnd.uniform(lo, hi) for _ in range(cnt)))
            fo.write(a)
            fo.write(b"\0" * (-len(a) % 32))
    fo.truncate(len(h) + off)
print(f"{len(T)} tensors, {(len(h) + off) / 1048576:.0f} MiB")
