#include "Qt/AviEncoders.h"
#include "Qt/avi/gwavi.h"
#include "Qt/throttle.h"

#include "x265.h"

namespace X265
{
static x265_param *param = nullptr;
static x265_picture *pic = nullptr;
static x265_picture pic_out;
static x265_encoder *hdl = nullptr;
static x265_nal *nal = nullptr;
static unsigned int i_nal = 0;

int init(int width, int height)
{
	double fps;
	unsigned int usec;

	fps = getBaseFrameRate();

	usec = (unsigned int)((1000000.0 / fps) + 0.50);

	param = x265_param_alloc();

	x265_param_default(param);

	/* Get default params for preset/tuning */
	//if (x265_param_default_preset(param, "medium", nullptr) < 0)
	//{
	//    goto x265_init_fail;
	//}

	/* Configure non-default params */
	param->internalCsp = X265_CSP_I420;
	param->sourceWidth = width;
	param->sourceHeight = height;
	param->bRepeatHeaders = 1;
	param->fpsNum = 1000000;
	param->fpsDenom = usec;

	/* Apply profile restrictions. */
	//if (x265_param_apply_profile(param, "high") < 0)
	//{
	//    goto x265_init_fail;
	//}

	if ((pic = x265_picture_alloc()) == nullptr)
	{
		goto x265_init_fail;
	}
	x265_picture_init(param, pic);

	hdl = x265_encoder_open(param);
	if (hdl == nullptr)
	{
		goto x265_init_fail;
	}

	return 0;

x265_init_fail:
	return -1;
}

int encode_frame(gwavi_t &avi, unsigned char *inBuf, int width, int height)
{
	int luma_size = width * height;
	int chroma_size = luma_size / 4;
	int ret = 0;
	int ofs;
	unsigned int flags = 0, totalPayload = 0;

	ofs = 0;
	pic->planes[0] = &inBuf[ofs]; ofs += luma_size;
	pic->planes[1] = &inBuf[ofs]; ofs += chroma_size;
	pic->planes[2] = &inBuf[ofs]; ofs += chroma_size;
	pic->stride[0] = width;
	pic->stride[1] = width / 2;
	pic->stride[2] = width / 2;

#if defined(MAX_SCALABLE_LAYERS) && (X265_BUILD >= 210) && (X265_BUILD < 213)
	/* Handle API changes for scalable layers output in x265 4.0 */
	x265_picture *pics[MAX_SCALABLE_LAYERS] = {nullptr};
	pics[0] = pic;
	ret = x265_encoder_encode(hdl, &nal, &i_nal, pic, pics);
#else
	ret = x265_encoder_encode(hdl, &nal, &i_nal, pic, &pic_out);
#endif

	if (ret <= 0)
	{
		return -1;
	}
	else if (i_nal > 0)
	{
		flags = 0;
		totalPayload = 0;

		if (IS_X265_TYPE_I(pic_out.sliceType))
		{
			flags |= gwavi_t::IF_KEYFRAME;
		}

		for (unsigned int i = 0; i < i_nal; i++)
		{
			totalPayload += nal[i].sizeBytes;
		}
		avi.add_frame(nal[0].payload, totalPayload, flags);
	}
	return ret;
}

int close(gwavi_t &avi)
{
	int ret;
	unsigned int flags = 0, totalPayload = 0;

	/* Flush delayed frames */
	while (hdl != nullptr)
	{
#if defined(MAX_SCALABLE_LAYERS) && (X265_BUILD >= 210) && (X265_BUILD < 213)
		/* Handle API changes for scalable layers output in x265 4.0 */
		x265_picture *pics[MAX_SCALABLE_LAYERS] = {nullptr};
		pics[0] = pic;
		ret = x265_encoder_encode(hdl, &nal, &i_nal, pic, pics);
#else
		ret = x265_encoder_encode(hdl, &nal, &i_nal, nullptr, &pic_out);
#endif

		if (ret <= 0)
		{
			break;
		}
		else if (i_nal > 0)
		{
			totalPayload = 0;
			flags = 0;

			if (IS_X265_TYPE_I(pic_out.sliceType))
			{
				flags |= gwavi_t::IF_KEYFRAME;
			}
			for (unsigned int i = 0; i < i_nal; i++)
			{
				totalPayload += nal[i].sizeBytes;
			}
			avi.add_frame(nal[0].payload, totalPayload, flags);
		}
	}

	x265_encoder_close(hdl);
	x265_picture_free(pic);
	x265_param_free(param);

	return 0;
}
}
