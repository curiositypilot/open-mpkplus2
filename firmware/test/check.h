/* shared by the host test files */
#pragma once
#include <stdio.h>
extern int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)
void test_seq(void);
void test_blob(void);
void test_wheel(void);
