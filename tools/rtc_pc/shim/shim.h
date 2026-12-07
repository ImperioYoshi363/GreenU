// Se incluye antes que todo (-include) al compilar stream.c en la PC.
#pragma once
#include <malloc.h>
#include <stdlib.h>
#define memalign(alineacion, n) malloc(n)
