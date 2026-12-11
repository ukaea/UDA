// Internal to the structures sources: not installed (the install glob in ../CMakeLists.txt does not reach this
// directory).
#pragma once

#include <structures/genStructs.h>

#include <cstdlib>
#include <cstring>

// Copy of a type definition's image: a type with no image (count 0, null pointer) has none in the copy either, which
// also keeps a null pointer out of memcpy (undefined behaviour, whatever the count). Sets the image and imagecount of
// anew from old.
// static inline, so that no symbol is exported from the libraries.
static inline void udaCopyTypeImage(USERDEFINEDTYPE* anew, const USERDEFINEDTYPE* old)
{
    anew->image = nullptr;
    anew->imagecount = 0;
    if (old->imagecount > 0 && old->image != nullptr) {
        anew->image = (char*)malloc(old->imagecount * sizeof(char));    // Copy pointer type (prevents double free)
        memcpy(anew->image, old->image, old->imagecount);
        anew->imagecount = old->imagecount;
    }
}
