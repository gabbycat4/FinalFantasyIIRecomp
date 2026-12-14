#pragma once
/*
 * ff2_affinity.h -- give the second core's guest thread a physical core of
 * its own and keep the main thread on the other cores sharing its L3 cache.
 * Call from the thread itself (SnesDesktopHostGame.pin_thread): the main
 * thread before the worker starts, the worker at its top. Linux only.
 * FF2_PIN=0 turns it off.
 */
enum { FF2_PIN_MAIN = 0, FF2_PIN_GUEST = 1 };
void Ff2Affinity_Pin(int role);
