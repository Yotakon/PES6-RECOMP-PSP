/* Comprobaciones de las pruebas de escritorio del comentarista (make -C tools/comm_tests). */
#ifndef PES6_COMM_TEST_SUPPORT_H
#define PES6_COMM_TEST_SUPPORT_H

#include <stdio.h>

static int g_failures;
#define CHECK(c) do { if (!(c)) { g_failures++; fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)
#define CHECK_EQ(a, b) do { const long long x_ = (long long)(a), y_ = (long long)(b); \
    if (x_ != y_) { g_failures++; fprintf(stderr, "%s:%d: %s = %lld, se esperaba %lld\n", __FILE__, __LINE__, #a, x_, y_); } } while (0)

#endif
