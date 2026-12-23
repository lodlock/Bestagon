/* SPDX-License-Identifier: MIT
 * Open declaration for building ggml-hexagon without the Hexagon SDK (YuE2-Android tools/hexagon-open).
 * Written for this project; see tools/hexagon-open/README.md for where each fact comes from. */
/* Layout, defaults and setters: Halide src/runtime/mini_qurt.h (MIT). */
#ifndef YHX_QURT_THREAD_H
#define YHX_QURT_THREAD_H
typedef unsigned int qurt_thread_t;
#define QURT_THREAD_ATTR_NAME_MAXLEN 16
#define QURT_THREAD_ATTR_TCB_PARTITION_DEFAULT 0
#define QURT_THREAD_ATTR_PRIORITY_DEFAULT 255
#define QURT_THREAD_ATTR_ASID_DEFAULT 0
#define QURT_THREAD_ATTR_AFFINITY_DEFAULT (-1)
#define QURT_THREAD_ATTR_BUS_PRIO_DEFAULT 255
#define QURT_THREAD_ATTR_TIMETEST_ID_DEFAULT (-2)
typedef struct _qurt_thread_attr {
    char name[QURT_THREAD_ATTR_NAME_MAXLEN];
    unsigned char tcb_partition;
    unsigned char affinity;
    unsigned short priority;
    unsigned char asid;
    unsigned char bus_priority;
    unsigned short timetest_id;
    unsigned int stack_size;
    void *stack_addr;
    unsigned char yhx_reserved[64]; /* zeroed room in case the OS structure is longer */
} qurt_thread_attr_t;
static inline void qurt_thread_attr_init(qurt_thread_attr_t *a) {
    __builtin_memset(a, 0, sizeof(*a));
    a->tcb_partition = QURT_THREAD_ATTR_TCB_PARTITION_DEFAULT;
    a->priority = QURT_THREAD_ATTR_PRIORITY_DEFAULT;
    a->asid = QURT_THREAD_ATTR_ASID_DEFAULT;
    a->affinity = (unsigned char)QURT_THREAD_ATTR_AFFINITY_DEFAULT;
    a->bus_priority = QURT_THREAD_ATTR_BUS_PRIO_DEFAULT;
    a->timetest_id = (unsigned short)QURT_THREAD_ATTR_TIMETEST_ID_DEFAULT;
}
static inline void qurt_thread_attr_set_name(qurt_thread_attr_t *a, const char *name) {
    unsigned i = 0;
    for (; name && name[i] && i < QURT_THREAD_ATTR_NAME_MAXLEN - 1; i++) a->name[i] = name[i];
    a->name[i] = 0;
}
static inline void qurt_thread_attr_set_stack_size(qurt_thread_attr_t *a, unsigned int s) { a->stack_size = s; }
static inline void qurt_thread_attr_set_stack_addr(qurt_thread_attr_t *a, void *p) { a->stack_addr = p; }
static inline void qurt_thread_attr_set_priority(qurt_thread_attr_t *a, unsigned short p) { a->priority = p; }
extern int qurt_thread_create(qurt_thread_t *tid, qurt_thread_attr_t *attr, void (*entry)(void *), void *arg);
extern int qurt_thread_join(unsigned int tid, int *status);
extern qurt_thread_t qurt_thread_get_id(void);
extern int qurt_thread_get_priority(qurt_thread_t tid);
extern int qurt_thread_set_priority(qurt_thread_t tid, unsigned short prio);
#endif
