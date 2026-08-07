#ifndef __BITMAPTYPES_H__
#define __BITMAPTYPES_H__

// The Image library reads and writes the BMP/DIB format, and uses the Win32 structures for
// it. Those structures are not really Windows API types though - they are the on-disk layout
// of the BMP file format itself, standardised and unchanged since 1993. On Windows they come
// from <windows.h>; everywhere else we define them here, so BMP support keeps working rather
// than being amputated from the Linux build.
//
// The layouts below must match the file format byte for byte. Do not reorder or resize the
// members, and do not remove the packing directives.
#ifndef _WIN32
#include <cstdint>

typedef uint32_t DWORD;
typedef uint16_t WORD;
typedef uint8_t BYTE;
typedef int32_t LONG;

#pragma pack(push, 1)

struct BITMAPFILEHEADER
{
	WORD bfType;
	DWORD bfSize;
	WORD bfReserved1;
	WORD bfReserved2;
	DWORD bfOffBits;
};

// The original OS/2 1.x bitmap header, 12 bytes. Still encountered in the wild, and the
// loader uses its size as the discriminator for which header version a file carries.
struct BITMAPCOREHEADER
{
	DWORD bcSize;
	WORD bcWidth;
	WORD bcHeight;
	WORD bcPlanes;
	WORD bcBitCount;
};

struct BITMAPINFOHEADER
{
	DWORD biSize;
	LONG biWidth;
	LONG biHeight;
	WORD biPlanes;
	WORD biBitCount;
	DWORD biCompression;
	DWORD biSizeImage;
	LONG biXPelsPerMeter;
	LONG biYPelsPerMeter;
	DWORD biClrUsed;
	DWORD biClrImportant;
};

struct RGBQUAD
{
	BYTE rgbBlue;
	BYTE rgbGreen;
	BYTE rgbRed;
	BYTE rgbReserved;
};

// The 3-byte colour table entry used by OS/2 1.x bitmaps, which pair with BITMAPCOREHEADER.
// Note the absence of the padding byte RGBQUAD has - the loader relies on the size
// difference to tell the two colour table formats apart.
struct RGBTRIPLE
{
	BYTE rgbtBlue;
	BYTE rgbtGreen;
	BYTE rgbtRed;
};

struct BITMAPINFO
{
	BITMAPINFOHEADER bmiHeader;
	RGBQUAD bmiColors[1];
};

#pragma pack(pop)

// Compression identifiers stored in BITMAPINFOHEADER::biCompression.
#define BI_RGB             0
#define BI_RLE8            1
#define BI_RLE4            2
#define BI_BITFIELDS       3
#define BI_JPEG            4
#define BI_PNG             5
#define BI_ALPHABITFIELDS  6

#endif // !_WIN32
#endif
