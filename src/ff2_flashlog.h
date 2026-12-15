/* Final Fantasy II -- flash and shake recorder (measurement only, FF2_FLASH_LOG=<file>). */
#pragma once
#include "ff2_ppudump.h"
void Ff2FlashLog_Field(const Ff2Field *f);   /* main thread, guest idle, after each drawn field */
