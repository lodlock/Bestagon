# SPDX-License-Identifier: MIT
"""For phone/NAR_SYNC_DESIGN.md (SYNC_EXP=kv-nar): checks in the pinned ggml's DSP source that a CONCAT whose three
tensors have one type, with the regular kernel, reaches them only through dma_queue_push(). Text checks, so a change to this
code fails here and has to be read again. Usage: audit_concat_dma.py <htp source dir>"""
import re, sys, pathlib

htp = pathlib.Path(sys.argv[1]); bad = []

def need(ok, what):
    print(("ok   " if ok else "FAIL ") + what)
    if not ok: bad.append(what)

def src(name):
    s = re.sub(r"/\*.*?\*/", " ", (htp / name).read_text(encoding="utf8").replace("\r\n", "\n"), flags=re.S)
    return re.sub(r"//[^\n]*", "", s)

def body(s, head):
    s = s[s.index(head + "(", s.index(head + "(")):]
    return s[:s.index("\n}\n")]

c, d, h = src("concat-ops.c"), src("dma-copy.h"), src("concat-ops.h")
need(re.search(r"HTP_CONCAT_KERNEL_REGULAR\s*=\s*1,", h) and re.search(r"struct htp_concat_kernel_params \{\s*uint8_t\s+kernel_type;", h),
     "kernel type 1 is the regular kernel and is the first byte of the parameters")
need(re.search(r"case HTP_CONCAT_KERNEL_REGULAR:\s*status = concat_regular\(octx, kparams\);\s*break;", c), "it runs concat_regular() and nothing else")
r = body(c, "static int concat_regular")
need(re.findall(r"[^\n;]*\bdata\b[^\n;]*;", r) == ["    view1.data += src0->ne[dim] * dst->nb[dim];"] and "memcpy" not in r and "HVX_" not in r,
     "concat_regular() only computes addresses")
s = body(c, "static void concat_regular_side")
same = re.search(r"if \(src->type == dst_view->type\) \{(.*?)\n    \}", s, re.S)
need(same and re.sub(r"\s+", " ", same.group(1)).strip() ==
     "dma_queue * q = octx->ctx->dma[0]; dma_cpy_sametype_sameshape_range(q, dst_view, src, dst_es, rstart, nrows); dma_queue_flush(q); return;",
     "same type: one DMA copy, waited for, then return")
need(re.search(r"\bdata\b", s) is None, "concat_regular_side() does not use the addresses itself")
need(not re.search(r"memcpy|memmove|HVX_|l2fetch|\*\s*\((?:const )?\w+\s*\*\)", d) and "dma_queue_push(" in d, "dma-copy.h only queues descriptors")
q = src("dma-queue.h")
need(len(re.findall(r"desc->(?:src|dst)_bypass\s*=\s*1;", q)) == 4 and not re.search(r"(src|dst)_bypass\s*=\s*[^1\s]", q), "every descriptor bypasses the caches")
# The new rows of K and V: CONCAT reads them by DMA in the same batch, so CPY must not leave them in the cache. This holds in every cache mode.
y = re.sub(r"\\\n", " ", src("cpy-ops.c"))
uses = [l.strip() for l in re.split(r"[;{}\n]", y) if re.search(r"->data\b", l)]
sync = [l for l in uses if "sync->data" in l]
rest = [l for l in uses if l not in sync and not re.match(r"(?:const )?dma_addr_t \w+\s*= |(?:dst|src0)_addr\s*= |dma_\w+\(|\.(?:src0|dst)_data\s*= ", l)]
need(len(uses) >= 12 and len(sync) == 1 and not rest, "cpy-ops.c uses tensor addresses only as DMA addresses (%d places)%s" % (len(uses), "".join("\n     " + l for l in rest)))
sys.exit(1 if bad else 0)
