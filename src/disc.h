#pragma once
#include <saturn/saturn.h>

/* Reads a whole file of the game disc. Returns 0 if it is missing, has another
   size or cannot be read. */
int disc_load(const char *name, void *target, uint32_t bytes);
