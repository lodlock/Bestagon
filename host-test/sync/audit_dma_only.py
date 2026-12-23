# SPDX-License-Identifier: MIT
"""Checks, in the pinned ggml's DSP source, the claim behind yhx_sync_dma_only(): SET_ROWS reaches its destination and
FLASH_ATTN_EXT reaches K and V only through dma_queue_push(). Text checks, so any change to this code fails here and
has to be read again. Usage: audit_dma_only.py <htp source dir>"""
import re, sys, pathlib

htp = pathlib.Path(sys.argv[1])
bad = []

def need(ok, what):
    print(("ok   " if ok else "FAIL ") + what)
    if not ok:
        bad.append(what)

def src(name):
    s = (htp / name).read_text(encoding="utf8").replace("\r\n", "\n")
    s = re.sub(r"/\*.*?\*/", " ", s, flags=re.S)
    return re.sub(r"//[^\n]*", "", s)

dq = src("dma-queue.h")
need(len(re.findall(r"desc->src_bypass\s*=\s*1;", dq)) == 2 and len(re.findall(r"desc->dst_bypass\s*=\s*1;", dq)) == 2
     and not re.search(r"(src|dst)_bypass\s*=\s*[^1\s]", dq), "every DMA descriptor sets src_bypass and dst_bypass")
others = [p.name for p in htp.glob("*.[ch]") if p.name != "dma-queue.h" and re.search(r"(src|dst)_bypass\s*=|dmstart\(|dmlink\(", src(p.name))]
need(not others, f"descriptors are only built in dma-queue.h {others}")

sr = src("set-rows-ops.c")
uses = re.findall(r"[^\n]*dst->data[^\n]*", sr)
need([u.strip() for u in uses] == [".dst_data       = octx->dst->data,"], "SET_ROWS: dst->data is only handed to the pipe state")
uses = [u.strip() for u in re.findall(r"[^\n]*\bdst_data\b[^\n]*", sr)]
need(len(uses) == 3 and uses[0].startswith("dma_addr_t") and uses[1].startswith("const dma_addr_t dst_addr = s->dst_data +"),
     "SET_ROWS: the pipe state's dst_data only becomes a DMA address")
body = sr[sr.index("static void set_rows_push_out("):]
body = body[:body.index("\n}\n")]
need(body.count("dst_addr") == 2 and re.search(r"dma_queue_push\(dma_q, dma_make_data\(dst_addr, out_spad\),", body) is not None,
     "SET_ROWS: that address is only a DMA destination")
need(not re.search(r"src\[2\]|dsts\[", sr), "SET_ROWS: src[2] is not used")
need("dma_queue_flush(dma_q);" in src("dma-pipeline.h"), "SET_ROWS: the pipe waits for its DMA")

fa = src("flash-attn-ops.c")
ptr = [l.strip() for l in fa.split("\n") if re.search(r"\b(k|v)\s*->\s*data\b", l)]
rx = re.compile(r"^const dma_addr_t (\w+) = [kv]->data \+ ")
names = {m.group(1) for m in map(rx.match, ptr) if m}
need(len(ptr) >= 10 and all(rx.match(l) for l in ptr), f"FLASH_ATTN_EXT: all {len(ptr)} uses of k->data / v->data are DMA addresses")
left = fa
for n in names:
    left = re.sub(rf"const dma_addr_t {n} = [^;]*;", " ", left)
    left = re.sub(rf"dma_queue_push\(dma_q, dma_make_data\([^,;]*(?:\[[^\]]*\])*, {n}\)", " ", left)
rest = []
for n in names:
    for m in re.finditer(rf"\b{n}\b", left):
        line = left[left.rfind("\n", 0, m.start()) + 1:left.find("\n", m.end())].strip()
        # v_src is also the name of a VTCM pointer of the tile code
        if n == "v_src" and re.search(r"void \*\s+v_src|args->v_src|src_stride, v_src, v_tiles_dst|HVX_Vector \* v_src|v_src\[[01]\]", line):
            continue
        rest.append(line)
need(not rest, f"FLASH_ATTN_EXT: {sorted(names)} are only DMA sources {rest[:3]}")
need(not re.search(r"(factx(?:->|\.)|octx->src\[[12]\]\s*->\s*)(k|v)?\s*->\s*data", fa) and not re.search(r"src\[[12]\]->data", fa),
     "FLASH_ATTN_EXT: no other route to K or V")
hdr = "".join(src(p.name) for p in htp.glob("*fa-*.h")) + src("hvx-flash-attn.h")
need(not re.search(r"\b(k|v)\s*->\s*data\b|src\[[12]\]", hdr), "FLASH_ATTN_EXT: kernel headers do not touch the tensors")
sys.exit(1 if bad else 0)
