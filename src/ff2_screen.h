/* Final Fantasy II -- screen type (FF2_SCREEN) and second core. */
#pragma once

void Ff2Screen_AfterConfig(void);   /* SnesDesktopHostGame.after_config */
int Ff2Screen_SecondCore(void);     /* SnesDesktopHostGame.emulation_thread */
void Ff2Screen_PinThread(int role); /* SnesDesktopHostGame.pin_thread */
double Ff2Screen_PresentationHz(double display_refresh); /* .presentation_hz (FF2_PPS) */
double Ff2Screen_SimulationHz(void);                     /* .simulation_hz_after_config */
int Ff2Screen_TvMode(void);                            /* TV 60 Hz / TV fill this session */
int Ff2Screen_TvLayers(void);                          /* TV mode with the GPU layers (FF2_TV_LAYERS=0 = off) */
int Ff2Screen_Wide(void);                                /* 16:9 picture (monitor, layers on, more than 60 pictures; FF2_WIDE=0 = off) */
int Ff2Screen_PicturesPerSecond(void);                   /* 60 / 120 / 240 (TV: 60) */
double Ff2Screen_FieldsPerPicture(void);                 /* 240: 0.25, 120: 0.5, else 1 */
