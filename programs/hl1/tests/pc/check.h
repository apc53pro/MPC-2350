#ifndef HL_CHECK_H
#define HL_CHECK_H
#include <stdio.h>
#include <stdlib.h>
#define CHECK(x) do { if (!(x)) { printf("%s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)
#define CHECK_EQ(a, b) do { long long a_ = (a), b_ = (b); if (a_ != b_) { \
    printf("%s:%d: %s is %lld, expected %lld\n", __FILE__, __LINE__, #a, a_, b_); exit(1); } } while (0)
#endif
