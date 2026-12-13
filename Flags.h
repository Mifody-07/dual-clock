#pragma once
#include <winrt/Windows.UI.h>
#include <winrt/Windows.UI.Xaml.Shapes.h>
#include <winrt/Windows.UI.Xaml.Media.Imaging.h>
#include <winrt/Windows.Storage.Streams.h>
#include <cmath>

extern "C" IMAGE_DOS_HEADER __ImageBase;
namespace flags {
namespace shapes = x::Shapes;
using Color = winrt::Windows::UI::Color;
constexpr Color white{255, 255, 255, 255};
constexpr Color red{255, 237, 41, 57};

template<class Shape>
void paint(c::Canvas const& canvas, Shape const& shape, Color color,
           double left, double top, double width, double height) {
    shape.Fill(x::Media::SolidColorBrush(color));
    shape.Width(width);
    shape.Height(height);
    c::Canvas::SetLeft(shape, left);
    c::Canvas::SetTop(shape, top);
    canvas.Children().Append(shape);
}

inline c::Canvas make(const Location& place) {
    c::Canvas flag;
    flag.Width(13.5);
    flag.Height(9);
    flag.VerticalAlignment(x::VerticalAlignment::Center);
    if (!wcscmp(place.code, L"RU")) {
        paint(flag, shapes::Rectangle(), white, 0, 0, 13.5, 3);
        paint(flag, shapes::Rectangle(), {255, 0, 57, 166}, 0, 3, 13.5, 3);
        paint(flag, shapes::Rectangle(), {255, 213, 43, 30}, 0, 6, 13.5, 3);
        return flag;
    }
    if (wcscmp(place.code, L"SG")) {
        constexpr size_t stride = 27 * 18 * 4;
        auto module = reinterpret_cast<HMODULE>(&__ImageBase);
        auto resource = FindResourceW(module, MAKEINTRESOURCEW(1), RT_RCDATA);
        if (!resource || place.flag >= SizeofResource(module, resource) / stride) return flag;
        auto data = static_cast<const BYTE*>(LockResource(LoadResource(module, resource)));
        if (!data) return flag;
        x::Media::Imaging::WriteableBitmap bitmap(27, 18);
        auto buffer = bitmap.PixelBuffer();
        if (buffer.Capacity() < stride) return flag;
        memcpy(buffer.data(), data + place.flag * stride, stride);
        bitmap.Invalidate();
        c::Image image;
        image.Width(13.5);
        image.Height(9);
        image.Source(bitmap);
        flag.Children().Append(image);
        return flag;
    }
    paint(flag, shapes::Rectangle(), red, 0, 0, 13.5, 4.5);
    paint(flag, shapes::Rectangle(), white, 0, 4.5, 13.5, 4.5);
    paint(flag, shapes::Ellipse(), white, .65, .45, 3.6, 3.6);
    paint(flag, shapes::Ellipse(), red, 1.45, .45, 3.6, 3.6);
    constexpr double step = 6.283185307179586 / 5;
    for (int i = 0; i < 5; ++i) {
        shapes::Polygon star;
        x::Media::PointCollection points;
        for (int j = 0; j < 10; ++j) {
            double r = j % 2 ? .21 : .51;
            points.Append({float(.51 + r * std::sin(step * j / 2)),
                           float(.51 - r * std::cos(step * j / 2))});
        }
        star.Points(points);
        paint(flag, star, white, 3.43 + 1.15 * std::sin(step * i),
              1.74 - 1.15 * std::cos(step * i), 1.02, 1.02);
    }
    return flag;
}
}
