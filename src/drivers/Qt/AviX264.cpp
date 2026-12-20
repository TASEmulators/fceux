#include "Qt/AviEncoders.h"
#include "Qt/avi/gwavi.h"

#include "x264.h"

namespace X264
{
static x264_param_t param;
static x264_picture_t pic;
static x264_picture_t pic_out;
static x264_t *hdl = nullptr;
static x264_nal_t *nal = nullptr;
static int i_nal = 0;
static int i_frame = 0;

int init(int width, int height)
{
	/* Get default params for preset/tuning */
	if (x264_param_default_preset(&param, "medium", nullptr) < 0)
	{
		goto x264_init_fail;
	}

	/* Configure non-default params */
	param.i_bitdepth = 8;
	param.i_csp = X264_CSP_I420;
	param.i_width = width;
	param.i_height = height;
	param.b_vfr_input = 0;
	param.b_repeat_headers = 1;
	param.b_annexb = 1;

	/* Apply profile restrictions. */
	if (x264_param_apply_profile(&param, "high") < 0)
	{
		goto x264_init_fail;
	}

	x264_picture_init(&pic);
	pic.img.i_csp = X264_CSP_I420;
	pic.img.i_plane = 3;
	pic.img.i_stride[0] = width;
	pic.img.i_stride[1] = width / 2;
	pic.img.i_stride[2] = width / 2;

	hdl = x264_encoder_open(&param);
	if (hdl == nullptr)
	{
		goto x264_init_fail;
	}
	i_frame = 0;

	return 0;

x264_init_fail:
	return -1;
}

int encode_frame(gwavi_t &avi, unsigned char *inBuf, int width, int height)
{
	int luma_size = width * height;
	int chroma_size = luma_size / 4;
	int i_frame_size = 0;
	unsigned int flags = 0;

	pic.img.plane[0] = inBuf;
	pic.img.plane[1] = inBuf + luma_size;
	pic.img.plane[2] = inBuf + luma_size + chroma_size;

	pic.i_pts = i_frame++;

	i_frame_size = x264_encoder_encode(hdl, &nal, &i_nal, &pic, &pic_out);

	if (i_frame_size < 0)
	{
		return -1;
	}
	else if (i_frame_size)
	{
		if (pic_out.b_keyframe)
		{
			flags |= gwavi_t::IF_KEYFRAME;
		}
		avi.add_frame(nal->p_payload, i_frame_size, flags);
	}
	return i_frame_size;
}

int close(gwavi_t &avi)
{
	int i_frame_size;
	unsigned int flags = 0;

	/* Flush delayed frames */
	while (x264_encoder_delayed_frames(hdl))
	{
		i_frame_size = x264_encoder_encode(hdl, &nal, &i_nal, nullptr, &pic_out);

		if (i_frame_size < 0)
		{
			break;
		}
		else if (i_frame_size)
		{
			flags = 0;

			if (pic_out.b_keyframe)
			{
				flags |= gwavi_t::IF_KEYFRAME;
			}
			avi.add_frame(nal->p_payload, i_frame_size, flags);
		}
	}

	x264_encoder_close(hdl);

	return 0;
}
}
