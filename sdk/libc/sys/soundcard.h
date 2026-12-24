#pragma once
/* For /dev/audio: 48,000 frames per second, 16 bit, two channels. Of the calls other systems have for their /dev/dsp there is this one. */
#include <sys/ioctl.h>
#define SNDCTL_DSP_GETODELAY 0x80045017ul   /* int *: bytes that were written and are not played yet */
