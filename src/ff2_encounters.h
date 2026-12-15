/* Final Fantasy II -- fewer random battles (FF2_ENCOUNTERS=100 | 50 | 25; Comfort menu). */
#pragma once

void Ff2Encounters_Changed(void);     /* Comfort menu: apply FF2_ENCOUNTERS now (guest frozen) */
void Ff2Encounters_AfterFrame(void);  /* every field: applies the setting once, counts steps and battles */
