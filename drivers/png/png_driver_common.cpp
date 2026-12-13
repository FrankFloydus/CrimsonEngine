/**************************************************************************/
/*  png_driver_common.cpp                                                 */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             GODOT ENGINE                               */
/*                        https://godotengine.org                         */
/**************************************************************************/
/* Copyright (c) 2014-present Godot Engine contributors (see AUTHORS.md). */
/* Copyright (c) 2007-2014 Juan Linietsky, Ariel Manzur.                  */
/*                                                                        */
/* Permission is hereby granted, free of charge, to any person obtaining  */
/* a copy of this software and associated documentation files (the        */
/* "Software"), to deal in the Software without restriction, including    */
/* without limitation the rights to use, copy, modify, merge, publish,    */
/* distribute, sublicense, and/or sell copies of the Software, and to     */
/* permit persons to whom the Software is furnished to do so, subject to  */
/* the following conditions:                                              */
/*                                                                        */
/* The above copyright notice and this permission notice shall be         */
/* included in all copies or substantial portions of the Software.        */
/*                                                                        */
/* THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,        */
/* EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF     */
/* MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. */
/* IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY   */
/* CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT,   */
/* TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE      */
/* SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.                 */
/**************************************************************************/

#include "png_driver_common.h"

#ifdef TOOLS_ENABLED
#include "core/config/engine.h"
#include "core/io/file_access.h"
#endif

#include <png.h>

namespace PNGDriverCommon {

// Print any warnings.
// On error, set explain and return true.
// Call should be wrapped in ERR_FAIL_COND
static bool check_error(const png_image &image) {
	const png_uint_32 failed = PNG_IMAGE_FAILED(image);
	if (failed & PNG_IMAGE_ERROR) {
		return true;
	} else if (failed) {
#ifdef TOOLS_ENABLED
		// suppress this warning, to avoid log spam when opening assetlib
		const static char *const noisy = "iCCP: known incorrect sRGB profile";
		const Engine *const eng = Engine::get_singleton();
		if (eng && eng->is_editor_hint() && !strcmp(image.message, noisy)) {
			return false;
		}
#endif
		WARN_PRINT(image.message);
	}
	return false;
}

Error png_to_image(const uint8_t *p_source, size_t p_size, bool p_force_linear, Ref<Image> p_image) {
	png_image png_img;
	memset(&png_img, 0, sizeof(png_img));
	png_img.version = PNG_IMAGE_VERSION;

	// fetch image properties
	int success = png_image_begin_read_from_memory(&png_img, p_source, p_size);
	ERR_FAIL_COND_V_MSG(check_error(png_img), ERR_FILE_CORRUPT, png_img.message);
	ERR_FAIL_COND_V(!success, ERR_FILE_CORRUPT);

	// flags to be masked out of input format to give target format
	const png_uint_32 format_mask = ~(
			// convert component order to RGBA
			PNG_FORMAT_FLAG_BGR | PNG_FORMAT_FLAG_AFIRST
			// convert 16 bit components to 8 bit
			| PNG_FORMAT_FLAG_LINEAR
			// convert indexed image to direct color
			| PNG_FORMAT_FLAG_COLORMAP);

	png_img.format &= format_mask;

	Image::Format dest_format;
	switch (png_img.format) {
		case PNG_FORMAT_GRAY:
			dest_format = Image::FORMAT_L8;
			break;
		case PNG_FORMAT_GA:
			dest_format = Image::FORMAT_LA8;
			break;
		case PNG_FORMAT_RGB:
			dest_format = Image::FORMAT_RGB8;
			break;
		case PNG_FORMAT_RGBA:
			dest_format = Image::FORMAT_RGBA8;
			break;
		default:
			png_image_free(&png_img); // only required when we return before finish_read
			ERR_PRINT("Unsupported png format.");
			return ERR_UNAVAILABLE;
	}

	if (!p_force_linear) {
		// assume 16 bit pngs without sRGB or gAMA chunks are in sRGB format
		png_img.flags |= PNG_IMAGE_FLAG_16BIT_sRGB;
	}

	const png_uint_32 stride = PNG_IMAGE_ROW_STRIDE(png_img);
	Vector<uint8_t> buffer;
	Error err = buffer.resize(PNG_IMAGE_BUFFER_SIZE(png_img, stride));
	if (err) {
		png_image_free(&png_img); // only required when we return before finish_read
		return err;
	}
	uint8_t *writer = buffer.ptrw();

	// read image data to buffer and release libpng resources
	success = png_image_finish_read(&png_img, nullptr, writer, stride, nullptr);
	ERR_FAIL_COND_V_MSG(check_error(png_img), ERR_FILE_CORRUPT, png_img.message);
	ERR_FAIL_COND_V(!success, ERR_FILE_CORRUPT);

	//print_line("png width: "+itos(png_img.width)+" height: "+itos(png_img.height));
	p_image->set_data(png_img.width, png_img.height, false, dest_format, buffer);

	return OK;
}

Error image_to_png(const Ref<Image> &p_image, Vector<uint8_t> &p_buffer, bool p_fast) {
	Ref<Image> source_image = p_image->duplicate();

	if (source_image->is_compressed()) {
		source_image->decompress();
	}

	ERR_FAIL_COND_V(source_image->is_compressed(), FAILED);

	png_image png_img;
	memset(&png_img, 0, sizeof(png_img));
	png_img.version = PNG_IMAGE_VERSION;
	png_img.width = source_image->get_width();
	png_img.height = source_image->get_height();
	if (p_fast) {
		png_img.flags = PNG_IMAGE_FLAG_FAST;
	}

	switch (source_image->get_format()) {
		case Image::FORMAT_L8:
			png_img.format = PNG_FORMAT_GRAY;
			break;
		case Image::FORMAT_LA8:
			png_img.format = PNG_FORMAT_GA;
			break;
		case Image::FORMAT_RGB8:
			png_img.format = PNG_FORMAT_RGB;
			break;
		case Image::FORMAT_RGBA8:
			png_img.format = PNG_FORMAT_RGBA;
			break;
		default:
			if (source_image->detect_alpha() != Image::ALPHA_NONE) {
				source_image->convert(Image::FORMAT_RGBA8);
				png_img.format = PNG_FORMAT_RGBA;
			} else {
				source_image->convert(Image::FORMAT_RGB8);
				png_img.format = PNG_FORMAT_RGB;
			}
	}

	const Vector<uint8_t> image_data = source_image->get_data();
	const uint8_t *reader = image_data.ptr();

	// we may be passed a buffer with existing content we're expected to append to
	const int buffer_offset = p_buffer.size();

	const size_t png_size_estimate = PNG_IMAGE_PNG_SIZE_MAX(png_img);

	// try with estimated size
	size_t compressed_size = png_size_estimate;
	int success = 0;
	{ // scope writer lifetime
		Error err = p_buffer.resize(buffer_offset + png_size_estimate);
		ERR_FAIL_COND_V(err, err);

		uint8_t *writer = p_buffer.ptrw();
		success = png_image_write_to_memory(&png_img, &writer[buffer_offset],
				&compressed_size, 0, reader, 0, nullptr);
		ERR_FAIL_COND_V_MSG(check_error(png_img), FAILED, png_img.message);
	}
	if (!success) {
		// buffer was big enough, must be some other error
		ERR_FAIL_COND_V(compressed_size <= png_size_estimate, FAILED);

		// write failed due to buffer size, resize and retry
		Error err = p_buffer.resize(buffer_offset + compressed_size);
		ERR_FAIL_COND_V(err, err);

		uint8_t *writer = p_buffer.ptrw();
		success = png_image_write_to_memory(&png_img, &writer[buffer_offset],
				&compressed_size, 0, reader, 0, nullptr);
		ERR_FAIL_COND_V_MSG(check_error(png_img), FAILED, png_img.message);
		ERR_FAIL_COND_V(!success, FAILED);
	}

	// trim buffer size to content
	Error err = p_buffer.resize(buffer_offset + compressed_size);
	ERR_FAIL_COND_V(err, err);

	return OK;
}

#ifdef TOOLS_ENABLED
static void grayscale_png_error(png_structp p_png, png_const_charp p_message) {
	png_longjmp(p_png, 1);
}

static void grayscale_png_warning(png_structp p_png, png_const_charp p_message) {
}

static void grayscale_png_read(png_structp p_png, png_bytep p_bytes, png_size_t p_length) {
	FileAccess *file = static_cast<FileAccess *>(png_get_io_ptr(p_png));
	if (file->get_buffer(p_bytes, p_length) != p_length) {
		png_error(p_png, "Incomplete PNG data");
	}
}

static void grayscale_png_write(png_structp p_png, png_bytep p_bytes, png_size_t p_length) {
	FileAccess *file = static_cast<FileAccess *>(png_get_io_ptr(p_png));
	if (!file->store_buffer(p_bytes, p_length)) {
		png_error(p_png, "Cannot write PNG data");
	}
}

static void grayscale_png_flush(png_structp p_png) {
	static_cast<FileAccess *>(png_get_io_ptr(p_png))->flush();
}

static Error read_grayscale_data(FileAccess &p_file, int p_max_axis, Vector2i &r_size, int &r_bits, Vector<uint8_t> &r_samples, Vector<png_bytep> &r_rows) {
	png_structp png = png_create_read_struct(PNG_LIBPNG_VER_STRING, nullptr, grayscale_png_error, grayscale_png_warning);
	if (!png) {
		return ERR_OUT_OF_MEMORY;
	}
	png_infop info = png_create_info_struct(png);
	if (!info) {
		png_destroy_read_struct(&png, nullptr, nullptr);
		return ERR_OUT_OF_MEMORY;
	}
	if (setjmp(png_jmpbuf(png))) {
		png_destroy_read_struct(&png, &info, nullptr);
		return ERR_FILE_CORRUPT;
	}
	png_set_read_fn(png, &p_file, grayscale_png_read);
	png_set_user_limits(png, p_max_axis, p_max_axis);
	png_read_info(png, info);
	const int color_type = png_get_color_type(png, info);
	if (color_type != PNG_COLOR_TYPE_GRAY && color_type != PNG_COLOR_TYPE_GRAY_ALPHA) {
		png_destroy_read_struct(&png, &info, nullptr);
		return ERR_UNAVAILABLE;
	}
	if (color_type == PNG_COLOR_TYPE_GRAY_ALPHA) {
		png_set_strip_alpha(png);
	}
	if (png_get_bit_depth(png, info) < 8) {
		png_set_expand_gray_1_2_4_to_8(png);
	}
	png_set_interlace_handling(png);
	png_read_update_info(png, info);
	const Vector2i size(png_get_image_width(png, info), png_get_image_height(png, info));
	const int bits = png_get_bit_depth(png, info);
	const size_t stride = png_get_rowbytes(png, info);
	const Error sample_error = r_samples.resize(stride * size.y);
	const Error row_error = r_rows.resize(size.y);
	if (sample_error != OK || row_error != OK) {
		png_destroy_read_struct(&png, &info, nullptr);
		return ERR_OUT_OF_MEMORY;
	}
	for (int y = 0; y < size.y; y++) {
		r_rows.write[y] = r_samples.ptrw() + y * stride;
	}
	png_read_image(png, r_rows.ptrw());
	png_read_end(png, info);
	png_destroy_read_struct(&png, &info, nullptr);
	r_size = size;
	r_bits = bits;
	return OK;
}

Error read_grayscale(FileAccess &p_file, int p_max_axis, Vector2i &r_size, int &r_bits, Vector<uint8_t> &r_samples) {
	// Keep the owning row buffer outside the libpng error jump frame.
	Vector<png_bytep> rows;
	return read_grayscale_data(p_file, p_max_axis, r_size, r_bits, r_samples, rows);
}

Error write_grayscale(FileAccess &p_file, Vector2i p_size, int p_bits, const Vector<uint8_t> &p_samples) {
	if (p_size.x < 1 || p_size.y < 1 || (p_bits != 8 && p_bits != 16)) {
		return ERR_INVALID_PARAMETER;
	}
	const size_t stride = size_t(p_size.x) * (p_bits / 8);
	if (size_t(p_samples.size()) != stride * p_size.y) {
		return ERR_INVALID_PARAMETER;
	}
	png_structp png = png_create_write_struct(PNG_LIBPNG_VER_STRING, nullptr, grayscale_png_error, grayscale_png_warning);
	if (!png) {
		return ERR_OUT_OF_MEMORY;
	}
	png_infop info = png_create_info_struct(png);
	if (!info) {
		png_destroy_write_struct(&png, nullptr);
		return ERR_OUT_OF_MEMORY;
	}
	if (setjmp(png_jmpbuf(png))) {
		png_destroy_write_struct(&png, &info);
		return ERR_FILE_CANT_WRITE;
	}
	png_set_write_fn(png, &p_file, grayscale_png_write, grayscale_png_flush);
	png_set_IHDR(png, info, p_size.x, p_size.y, p_bits, PNG_COLOR_TYPE_GRAY, PNG_INTERLACE_NONE, PNG_COMPRESSION_TYPE_DEFAULT, PNG_FILTER_TYPE_DEFAULT);
	png_write_info(png, info);
	const uint8_t *samples = p_samples.ptr();
	for (int y = 0; y < p_size.y; y++) {
		png_write_row(png, samples + y * stride);
	}
	png_write_end(png, info);
	png_destroy_write_struct(&png, &info);
	return OK;
}
#endif
} // namespace PNGDriverCommon
