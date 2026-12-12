/* Icons and screenshots: fetched in the background and kept on the SD card. */
#pragma once
#include "app.h"
#include <citro2d.h>

void images_start(void);
void images_stop(void);
/* While drawing a frame. false until the picture is there; asking for it is
   what gets it loaded. *failed (may be NULL) is set when it cannot be had. */
bool images_get(const char *url, C2D_Image *out, bool *failed);
/* Deletes the pictures kept on the SD card; how many there were. */
int images_clear_cache(void);
