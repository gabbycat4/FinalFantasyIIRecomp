/* Final Fantasy II -- Phase 4: the field as GPU layers (general SNES mode 1 builder). */
#pragma once
#include <stddef.h>
#include <stdint.h>
#include "ff2_ppudump.h"

int Ff2Layers_Wanted(void);                     /* capture every field? (240/120 with layers on) */
void Ff2Layers_AfterField(const Ff2Field *f);  /* main thread, guest idle: hand the field to the builder */
void Ff2Layers_ComfortChanged(void);           /* Comfort menu: re-read the live FF2_* switches */
void Ff2Layers_WaitIdle(void);                  /* before the next capture overwrites the field */
/* SnesDesktopHostGame.draw_frame / .draw_inbetween: submit this field's layers. */
int Ff2Layers_DrawFrame(uint8_t *dst, size_t pitch, const uint8_t *field, int width, int height,
                         double alpha);
int Ff2Layers_DrawInbetween(uint8_t *dst, size_t pitch, const uint8_t *field, int width, int height,
                             double alpha);
