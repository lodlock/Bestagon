// SPDX-License-Identifier: MIT
// Desktop unit test for patched htp-drv.cpp (YHX_OPEN_HOST=1) + htp_iface_stub_open.c.
// Runs in four isolated subprocess modes: missing_lib, missing_sym, minimal_ok, full_ok.
#include <dlfcn.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "ggml.h"
#include "htp-drv.h"
#include "htp_iface.h"

extern "C" void ggml_log_internal(enum ggml_log_level level, const char * format, ...) {
    (void) level;
    va_list args;
    va_start(args, format);
    vfprintf(stderr, format, args);
    va_end(args);
}

int opt_verbose = 0;
static int g_checks = 0;

#define CHECK(cond) do {                                                \
    g_checks++;                                                         \
    if (!(cond)) {                                                      \
        fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        return 1;                                                       \
    }                                                                   \
} while (0)

static int *sym_int(void *h, const char *n) { return (int *) dlsym(h, n); }

int main(int argc, char **argv) {
    if (argc != 2) {
        fprintf(stderr, "usage: %s missing_lib|missing_sym|minimal_ok|full_ok\n", argv[0]);
        return 2;
    }
    const char *mode = argv[1];

    if (strcmp(mode, "missing_lib") == 0) {
        CHECK(htpdrv_init() == AEE_EUNABLETOLOAD);
        CHECK(!htpdrv_has_read_noblock());
        CHECK(rpcmem_alloc(RPCMEM_HEAP_ID_SYSTEM, RPCMEM_DEFAULT_FLAGS, 64) == nullptr);
        CHECK(rpcmem_alloc2(RPCMEM_HEAP_ID_SYSTEM, RPCMEM_DEFAULT_FLAGS, 64) == nullptr);
        CHECK(rpcmem_to_fd(nullptr) == -1);
        rpcmem_free(nullptr);
        CHECK(fastrpc_mmap(3, 1, nullptr, 0, 64, FASTRPC_MAP_FD) == AEE_EUNABLETOLOAD);
        CHECK(fastrpc_munmap(3, 1, nullptr, 64) == AEE_EUNABLETOLOAD);
        remote_handle64 h = 0;
        CHECK(htp_iface_open("file:///x", &h) == AEE_EUNABLETOLOAD);
        CHECK(htp_iface_stop(0) == AEE_EUNABLETOLOAD);
        CHECK(htp_iface_close(0) == AEE_EUNABLETOLOAD);
        CHECK(remote_system_request(nullptr) == AEE_EUNSUPPORTEDAPI);
        CHECK(htpdrv_get_domain(CDSP_DOMAIN_ID) == nullptr);
        CHECK(htpdrv_set_dsp_search_path(CDSP_DOMAIN_ID, "/tmp/x", "test") == AEE_EUNSUPPORTEDAPI);
        int arch = 0;
        CHECK(htpdrv_get_arch(CDSP_DOMAIN_ID, &arch) == AEE_EUNSUPPORTEDAPI);
        printf("test_htp_drv_open[missing_lib]: PASS (%d checks)\n", g_checks);
        return 0;
    }

    if (strcmp(mode, "missing_sym") == 0) {
        CHECK(htpdrv_init() == AEE_EUNABLETOLOAD);
        // Must have reset even optional symbols loaded before dspqueue_create failed
        CHECK(!htpdrv_has_read_noblock());
        remote_handle64 h = 0;
        CHECK(remote_handle64_open("file:///x", &h) == AEE_EUNABLETOLOAD);
        CHECK(rpcmem_alloc(RPCMEM_HEAP_ID_SYSTEM, RPCMEM_DEFAULT_FLAGS, 64) == nullptr);
        CHECK(fastrpc_mmap(3, 1, nullptr, 0, 64, FASTRPC_MAP_FD) == AEE_EUNABLETOLOAD);
        printf("test_htp_drv_open[missing_sym]: PASS (%d checks)\n", g_checks);
        return 0;
    }

    if (strcmp(mode, "minimal_ok") == 0) {
        CHECK(htpdrv_init() == AEE_SUCCESS);
        CHECK(htpdrv_init() == AEE_SUCCESS); // idempotent
        CHECK(!htpdrv_has_read_noblock());
        CHECK(htpdrv_get_domain(CDSP_DOMAIN_ID) == nullptr);
        CHECK(htpdrv_set_dsp_search_path(CDSP_DOMAIN_ID, "/tmp/x", "test") == AEE_EUNSUPPORTEDAPI);
        CHECK(htpdrv_set_dsp_search_path(CDSP_DOMAIN_ID, "", "test") == AEE_SUCCESS);
        int arch = 0;
        CHECK(htpdrv_get_arch(CDSP_DOMAIN_ID, &arch) == AEE_SUCCESS && arch == 81);

        void *p = rpcmem_alloc2(RPCMEM_HEAP_ID_SYSTEM, RPCMEM_DEFAULT_FLAGS, 128);
        CHECK(p != nullptr && rpcmem_to_fd(p) == 17);
        rpcmem_free(p);

        dspqueue_t q = nullptr;
        CHECK(dspqueue_create(CDSP_DOMAIN_ID, 0, 1024, 1024, nullptr, nullptr, nullptr, &q) == AEE_SUCCESS);
        CHECK(dspqueue_read(q, nullptr, 0, nullptr, nullptr, 0, nullptr, nullptr, 0) == AEE_SUCCESS);
        CHECK(dspqueue_close(q) == AEE_SUCCESS);

        system_req_payload req = {};
        req.id = FASTRPC_GET_DOMAINS;
        CHECK(remote_system_request(&req) == AEE_EUNSUPPORTEDAPI);

        void *lib = dlopen("libcdsprpc.so", RTLD_NOW | RTLD_LOCAL);
        CHECK(lib != nullptr);
        CHECK(*sym_int(lib, "fake_alloc_calls") == 1);
        CHECK(*sym_int(lib, "fake_read_calls") == 1);
        CHECK(*sym_int(lib, "fake_queue_close_calls") == 1);
        dlclose(lib);
        printf("test_htp_drv_open[minimal_ok]: PASS (%d checks)\n", g_checks);
        return 0;
    }

    if (strcmp(mode, "full_ok") == 0) {
        CHECK(htpdrv_init() == AEE_SUCCESS);
        CHECK(htpdrv_has_read_noblock());
        int arch = 0;
        CHECK(htpdrv_get_arch(CDSP_DOMAIN_ID, &arch) == AEE_SUCCESS && arch == 81);

        // Domain discovery via public FASTRPC_GET_DOMAINS
        system_req_payload req = {};
        req.id = FASTRPC_GET_DOMAINS;
        req.sys.flags = DOMAINS_LIST_FLAGS_SET_TYPE(0, FASTRPC_NSP);
        CHECK(remote_system_request(&req) == AEE_SUCCESS && req.sys.num_domains == 1);
        fastrpc_domain dom = {};
        req.sys.domains = &dom;
        req.sys.max_domains = 1;
        CHECK(remote_system_request(&req) == AEE_SUCCESS);
        CHECK(dom.id == CDSP_DOMAIN_ID && dom.type == FASTRPC_NSP && dom.status == 1);
        CHECK(strcmp(dom.name, CDSP_DOMAIN_NAME) == 0);

        // Buffer alloc/map/unmap/free
        void *p = rpcmem_alloc2(RPCMEM_HEAP_ID_SYSTEM, RPCMEM_DEFAULT_FLAGS, 256);
        CHECK(p != nullptr && rpcmem_to_fd(p) == 17);
        CHECK(fastrpc_mmap(CDSP_DOMAIN_ID, 17, p, 0, 256, FASTRPC_MAP_FD) == AEE_SUCCESS);

        // Queue create/export/write/read_noblock/close
        dspqueue_t q = nullptr;
        uint64_t qid = 0;
        CHECK(dspqueue_create(CDSP_DOMAIN_ID, 0, 1024, 1024, nullptr, nullptr, nullptr, &q) == AEE_SUCCESS);
        CHECK(dspqueue_export(q, &qid) == AEE_SUCCESS && qid == 0xabcdef0123456789ULL);
        CHECK(dspqueue_write(q, 0, 0, nullptr, 0, nullptr, 0) == AEE_SUCCESS);
        CHECK(dspqueue_read(q, nullptr, 0, nullptr, nullptr, 0, nullptr, nullptr, 0) == AEE_SUCCESS);

        // Full htp_iface session lifecycle through open stub
        remote_handle64 h = 0;
        CHECK(htp_iface_open("file:///libggml-htp-v81.so?htp_iface_skel_handle_invoke&_modver=1.0", &h) == AEE_SUCCESS);
        uint32 nt = 0, nh = 0, nm = 0; uint64 vt = 0;
        CHECK(htp_iface_hwinfo(h, &nt, &nh, &nm, &vt) == AEE_SUCCESS);
        CHECK(nt == 10 && nh == 8 && nm == 0 && vt == 8ULL * 1024 * 1024);
        CHECK(htp_iface_start(h, 0, qid, nh, nm, vt, 1024ULL * 1024 * 1024, 6) == AEE_SUCCESS);
        CHECK(htp_iface_mmap(h, 17, 256) == AEE_SUCCESS);
        CHECK(htp_iface_munmap(h, 17) == AEE_SUCCESS);
        htp_iface_pmu_conf pmu = {};
        CHECK(htp_iface_profiler(h, 1, &pmu) == AEE_SUCCESS);
        CHECK(htp_iface_etm(h, 1) == AEE_SUCCESS);
        CHECK(htp_iface_stop(h) == AEE_SUCCESS);
        CHECK(htp_iface_close(h) == AEE_SUCCESS);

        CHECK(dspqueue_close(q) == AEE_SUCCESS);
        CHECK(fastrpc_munmap(CDSP_DOMAIN_ID, 17, p, 256) == AEE_SUCCESS);
        rpcmem_free(p);

        void *lib = dlopen("libcdsprpc.so", RTLD_NOW | RTLD_LOCAL);
        CHECK(lib != nullptr);
        CHECK(*sym_int(lib, "fake_alloc2_calls") == 1);
        CHECK(*sym_int(lib, "fake_free_calls") == 1);
        CHECK(*sym_int(lib, "fake_mmap_calls") == 1);
        CHECK(*sym_int(lib, "fake_munmap_calls") == 1);
        CHECK(*sym_int(lib, "fake_read_noblock_calls") == 1);
        CHECK(*sym_int(lib, "fake_read_calls") == 0);
        CHECK(*sym_int(lib, "fake_queue_create_calls") == 1);
        CHECK(*sym_int(lib, "fake_queue_close_calls") == 1);
        CHECK(*sym_int(lib, "fake_open_calls") == 1);
        CHECK(*sym_int(lib, "fake_invoke_calls") == 7);
        CHECK(*sym_int(lib, "fake_close_calls") == 1);
        CHECK(*sym_int(lib, "fake_sysreq_calls") == 2);

        // Error propagation
        *sym_int(lib, "fake_force_err") = AEE_EFAILED;
        CHECK(htp_iface_open("file:///x", &h) == AEE_EFAILED);
        CHECK(htp_iface_start(h, 0, qid, 8, 0, vt, 0, 0) == AEE_EFAILED);
        CHECK(htp_iface_close(h) == AEE_EFAILED);
        CHECK(htpdrv_get_arch(CDSP_DOMAIN_ID, &arch) == AEE_EFAILED);
        *sym_int(lib, "fake_force_err") = 0;
        dlclose(lib);

        printf("test_htp_drv_open[full_ok]: PASS (%d checks)\n", g_checks);
        return 0;
    }

    fprintf(stderr, "unknown mode: %s\n", mode);
    return 2;
}
