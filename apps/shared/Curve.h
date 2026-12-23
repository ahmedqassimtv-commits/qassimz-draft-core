#pragma once
// A value that changes over time, as the interfaces draw and edit it: points in time order and the way from each to the
// next. It is the engine's own reading of keyframes (qd/anim/Keyframes.h), so a line drawn with it is the value played.
#include <algorithm>
#include <cmath>
#include <vector>

#include "qassimz/draft.h"

namespace curve {

enum Kind { Linear = 0, Bezier = 1, Hold = 4, EaseIn = 5, EaseOut = 6 };

using Point = qd_curve_point;

// How far a change has come when `x` of its time has gone, for the curve (0,0) (x1,y1) (x2,y2) (1,1).
inline double eased(const Point& p, double x) {
    const auto at = [](double a, double b, double t) { return 3 * (1 - t) * (1 - t) * t * a + 3 * (1 - t) * t * t * b + t * t * t; };
    double lo = 0, hi = 1, t = x;
    for (int i = 0; i < 30; ++i) {  // x grows with t, so halving always finds it
        t = (lo + hi) / 2;
        (at(p.x1, p.x2, t) < x ? lo : hi) = t;
    }
    return at(p.y1, p.y2, t);
}

inline double valueAt(const std::vector<Point>& points, double time, double without) {
    if (points.empty()) return without;
    if (time <= points.front().time) return points.front().value;
    if (time >= points.back().time) return points.back().value;
    const auto next = std::upper_bound(points.begin(), points.end(), time, [](double t, const Point& p) { return t < p.time; });
    const Point& a = *(next - 1);
    if (a.kind == Hold) return a.value;
    double t = (time - a.time) / (next->time - a.time);
    if (a.kind != Linear) t = eased(a, t);
    return a.value + (next->value - a.value) * t;
}

// The points with one more at `time`, where the line is unless `value` says otherwise. Returns its place. A point that
// is already there takes the value.
inline std::size_t put(std::vector<Point>& points, double time, double value, double close) {
    for (std::size_t i = 0; i < points.size(); ++i)
        if (std::fabs(points[i].time - time) < close) {
            points[i].value = value;
            return i;
        }
    const auto at = std::lower_bound(points.begin(), points.end(), time, [](const Point& p, double t) { return p.time < t; });
    Point p{};
    p.time = time;
    p.value = value;
    const auto in = points.insert(at, p);  // on its own line: begin() read before the insert would be the old storage
    return std::size_t(in - points.begin());
}

}  // namespace curve
