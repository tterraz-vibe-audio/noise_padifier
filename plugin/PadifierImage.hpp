/*
 * Noise Padifier - an image drawn into the response: seen in a spectrogram of the pad.
 *
 * Copyright (C) 2026 Padifier authors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * The interface reads a picture file (PNG, JPEG, BMP, GIF, TGA), reduces it to kWidth x kHeight
 * grey levels (area average; transparent parts on black; luma 0.2126 R + 0.7152 G + 0.0722 B of
 * the sRGB values) and sends it to the DSP as the state "image", saved with the project:
 *   "PIMG1 <width> <height> <base64 of the grey levels, rows from the top>[ <file name>]".
 * NoiseIR.hpp then multiplies the gain of the response, per frame and frequency, by the image:
 * x = time over the length, y = frequency from Low (bottom) to min(20 kHz, fs / 2) (top), on a
 * log or linear scale; a grey level l (0 .. 1) gives kFloorDb x (1 - l) dB, outside the image
 * kFloorDb.  The DSP, the interface (map, thumbnail) and the tests share this file.
 */
#ifndef PADIFIER_IMAGE_HPP_INCLUDED
#define PADIFIER_IMAGE_HPP_INCLUDED

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace PadifierImage {

static const int kWidth = 256;          // columns: time
static const int kHeight = 128;         // rows: frequency
static const double kFloorDb = -60.0;   // black
static const double kTopHz = 20000.0;   // top of the image (at most fs / 2)
static const size_t kMaxNameBytes = 60;
static const char* const kTag = "PIMG1";

struct Image {
    std::vector<uint8_t> grey;   // kWidth x kHeight, rows from the top (highest frequency)
    std::string name;            // file name, for the display only
};

using Shared = std::shared_ptr<const Image>;

// file name without its folder, control characters removed, at most kMaxNameBytes bytes (UTF-8
// sequences kept whole)
static inline std::string baseName(const char* const path)
{
    const char* b = path;
    for (const char* c = path; *c != '\0'; ++c)
        if (*c == '/' || *c == '\\')
            b = c + 1;
    std::string n;
    for (const char* c = b; *c != '\0'; ++c)
        if (static_cast<unsigned char>(*c) >= 32 && *c != 127)
            n += *c;
    if (n.size() > kMaxNameBytes)
    {
        size_t cut = kMaxNameBytes;
        while (cut > 0 && (static_cast<unsigned char>(n[cut]) & 0xC0) == 0x80)
            --cut;
        n.resize(cut);
    }
    return n;
}

// rgba: w x h pixels, 4 bytes each, rows from the top; path: of the file (its name is kept)
static inline Image fromRGBA(const uint8_t* const rgba, const int w, const int h, const char* const path)
{
    Image im;
    im.name = baseName(path);
    im.grey.resize(static_cast<size_t>(kWidth) * kHeight);
    std::vector<double> luma(static_cast<size_t>(w) * h);
    for (size_t i = 0; i < luma.size(); ++i)
    {
        const uint8_t* const p = rgba + 4 * i;
        luma[i] = (0.2126 * p[0] + 0.7152 * p[1] + 0.0722 * p[2]) * (p[3] / 255.0);
    }
    // area average: each pixel of the result covers sx x sy pixels of the source
    const double sx = static_cast<double>(w) / kWidth, sy = static_cast<double>(h) / kHeight;
    for (int Y = 0; Y < kHeight; ++Y)
        for (int X = 0; X < kWidth; ++X)
        {
            const double x0 = X * sx, x1 = x0 + sx, y0 = Y * sy, y1 = y0 + sy;
            double sum = 0.0, area = 0.0;
            for (int y = static_cast<int>(y0); y < h && y < y1; ++y)
            {
                const double wy = std::fmin(y + 1.0, y1) - std::fmax(static_cast<double>(y), y0);
                for (int x = static_cast<int>(x0); x < w && x < x1; ++x)
                {
                    const double a = wy * (std::fmin(x + 1.0, x1) - std::fmax(static_cast<double>(x), x0));
                    sum += a * luma[static_cast<size_t>(y) * w + x];
                    area += a;
                }
            }
            const double v = area > 0.0 ? sum / area : 0.0;
            im.grey[static_cast<size_t>(Y) * kWidth + X] = static_cast<uint8_t>(std::lround(std::fmin(std::fmax(v, 0.0), 255.0)));
        }
    return im;
}

static const char kBase64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

static inline std::string encode(const Image& im)
{
    std::string s = std::string(kTag) + " " + std::to_string(kWidth) + " " + std::to_string(kHeight) + " ";
    const std::vector<uint8_t>& d = im.grey;
    for (size_t i = 0; i < d.size(); i += 3)
    {
        const uint32_t v = (static_cast<uint32_t>(d[i]) << 16) | (i + 1 < d.size() ? static_cast<uint32_t>(d[i + 1]) << 8 : 0u)
                         | (i + 2 < d.size() ? d[i + 2] : 0u);
        s += kBase64[(v >> 18) & 63];
        s += kBase64[(v >> 12) & 63];
        s += i + 1 < d.size() ? kBase64[(v >> 6) & 63] : '=';
        s += i + 2 < d.size() ? kBase64[v & 63] : '=';
    }
    if (!im.name.empty())
        s += " " + im.name;
    return s;
}

// nullptr: empty or not an image of this format (the response is then without image)
static inline Shared decode(const char* const text)
{
    if (text == nullptr)
        return nullptr;
    const std::string head = std::string(kTag) + " " + std::to_string(kWidth) + " " + std::to_string(kHeight) + " ";
    if (std::strncmp(text, head.c_str(), head.size()) != 0)
        return nullptr;
    const char* c = text + head.size();
    std::shared_ptr<Image> im = std::make_shared<Image>();
    const size_t n = static_cast<size_t>(kWidth) * kHeight;
    im->grey.reserve(n);
    uint32_t acc = 0;
    int bits = 0;
    for (; *c != '\0' && *c != ' '; ++c)
    {
        if (*c == '=')
            continue;
        const char* const k = std::strchr(kBase64, *c);
        if (k == nullptr)
            return nullptr;
        acc = (acc << 6) | static_cast<uint32_t>(k - kBase64);
        bits += 6;
        if (bits >= 8)
        {
            bits -= 8;
            im->grey.push_back(static_cast<uint8_t>((acc >> bits) & 255u));
        }
    }
    if (im->grey.size() != n)
        return nullptr;
    if (*c == ' ')
        im->name = baseName(c + 1);
    return im;
}

// grey level 0 .. 1 at u (time, 0 .. 1 left to right) and v (0 bottom .. 1 top), bilinear
static inline double level(const Image& im, const double u, const double v)
{
    const double x = std::fmin(std::fmax(u, 0.0), 1.0) * (kWidth - 1);
    const double y = (1.0 - std::fmin(std::fmax(v, 0.0), 1.0)) * (kHeight - 1);
    const int x0 = std::min(static_cast<int>(x), kWidth - 2), y0 = std::min(static_cast<int>(y), kHeight - 2);
    const double a = x - x0, b = y - y0;
    const uint8_t* const g = &im.grey[static_cast<size_t>(y0) * kWidth + x0];
    const double top = (1.0 - a) * g[0] + a * g[1], bottom = (1.0 - a) * g[kWidth] + a * g[kWidth + 1];
    return ((1.0 - b) * top + b * bottom) / 255.0;
}

// gain of a grey level: kFloorDb (black) .. 0 dB (white)
static inline double gain(const double grey) { return std::pow(10.0, kFloorDb * (1.0 - grey) / 20.0); }

}   // namespace PadifierImage

#endif
