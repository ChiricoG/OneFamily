#include <stdint.h>
#include <orbis/libkernel.h>
#include <orbis/VideoOut.h>
#include <orbis/Sysmodule.h>

#ifndef GRAPHICS_H
#define GRAPHICS_H

#ifdef GRAPHICS_USES_FONT
#include <proto-include.h>
#endif

// Color is used to pack together RGB information, and is used for every function that draws colored pixels.
struct Color
{
    uint8_t r;
    uint8_t g;
    uint8_t b;
};

class Scene2D
{
#ifdef GRAPHICS_USES_FONT
	FT_Library ftLib;
#endif
	
	int width;
	int height;
	int depth;
	int video;
	
	off_t directMemOff;
	size_t directMemAllocationSize;
	
	uintptr_t videoMemSP;
	void *videoMem;
	
	char **frameBuffers;
	OrbisKernelEqueue flipQueue;
	OrbisVideoOutBufferAttribute attr;
	
	int frameBufferSize;
	int frameBufferCount;
	
	int activeFrameBufferIdx;
	uint32_t *ramBackBuffer;

	bool initFlipQueue();
	bool allocateFrameBuffers(int num);
	char *allocateDisplayMem(size_t size);
	bool allocateVideoMem(size_t size, int alignment);
	void deallocateVideoMem();

public:
	Scene2D(int w, int h, int pixelDepth);
	~Scene2D();
	
	bool Init(size_t memSize, int numFrameBuffers);
	
	void SetActiveFrameBuffer(int index);
	void SubmitFlip(int frameID);
	
	void FrameWait(int frameID);
	void FrameBufferSwap();
	void FrameBufferClear();
	void FrameBufferFill(Color color);
	
	void DrawPixel(int x, int y, Color color);
	// Inline: called for every pixel of texts, icons and round corners
	inline void DrawPixelBlend(int x, int y, Color color, uint8_t alpha)
	{
		if ((unsigned)x >= (unsigned)this->width || (unsigned)y >= (unsigned)this->height || alpha == 0) return;
		uint32_t* fb = GetActiveFrameBuffer();
		if (!fb) return;
		uint32_t* p = fb + y * this->width + x;
		uint32_t a = alpha + (alpha >> 7), invA = 256 - a, bg = *p; // 0..256: a shift instead of a division
		uint32_t r = (color.r * a + ((bg >> 16) & 0xFF) * invA) >> 8;
		uint32_t g = (color.g * a + ((bg >> 8) & 0xFF) * invA) >> 8;
		uint32_t b = (color.b * a + (bg & 0xFF) * invA) >> 8;
		*p = 0x80000000 | (r << 16) | (g << 8) | b;
	}
	void DrawRectangle(int x, int y, int w, int h, Color color);
	void CopyToActiveBuffer(const uint32_t* srcPixels);
	
	uint32_t* GetActiveFrameBuffer() const {
		if (this->ramBackBuffer) return this->ramBackBuffer;
		if (!this->frameBuffers) return 0;
		return (uint32_t*)this->frameBuffers[this->activeFrameBufferIdx];
	}
	uint32_t* GetBackBuffer() const { return this->ramBackBuffer; }
	int GetWidth() const { return this->width; }
	int GetHeight() const { return this->height; }
	
#ifdef GRAPHICS_USES_FONT
	bool InitFont(FT_Face *face, const char *fontPath, int fontSize);
	void SetFallbackFont(FT_Face face, FT_Face fallback);
	void DrawText(char *txt, FT_Face face, int startX, int startY, Color bgColor, Color fgColor);
	void DrawTextContainer(char *txt, FT_Face face, int startX, int startY, int maxW, int maxH, Color bgColor, Color fgColor);
	int  GetTextWidth(const char *txt, FT_Face face);
#endif
};

#endif
