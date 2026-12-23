#ifndef FCEUX_AVI_ENCODERS_H
#define FCEUX_AVI_ENCODERS_H

class gwavi_t;

#ifdef _USE_X264
namespace X264
{
int init(int width, int height);
int encode_frame(gwavi_t &avi, unsigned char *inBuf, int width, int height);
int close(gwavi_t &avi);
}
#endif

#ifdef _USE_X265
namespace X265
{
int init(int width, int height);
int encode_frame(gwavi_t &avi, unsigned char *inBuf, int width, int height);
int close(gwavi_t &avi);
}
#endif

#endif
