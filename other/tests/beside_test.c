// The library of LibraryBeside.hx.
#define HL_NAME(n) beside_test_##n
#include <hl.h>

HL_PRIM int HL_NAME(answer)() {
	return 42;
}

DEFINE_PRIM(_I32, answer, _NO_ARG);
