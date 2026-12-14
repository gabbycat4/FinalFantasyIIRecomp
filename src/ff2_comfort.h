#ifndef FF2_COMFORT_H
#define FF2_COMFORT_H
/* Comfort menu (src/ff2_comfort.c): Ctrl+M / Select+L, settings in config.ini [Comfort]. */
struct SnesHostGameMenu;
extern const struct SnesHostGameMenu kFf2ComfortMenu;
void Ff2Comfort_AfterConfig(void);   /* before every FF2_* switch is read */
#endif
