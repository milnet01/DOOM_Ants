#include "../new_view.h"
#include "check_util.h"

#include <limits>
#include <numbers>

static new_view::Camera camera(double degrees)
{
    const double yaw = degrees * std::numbers::pi / 180.0;
    const float c = std::cos(yaw), s = std::sin(yaw);
    return { { c, s, 0.0f }, { s, -c, 0.0f }, 1.0f };
}

static void checkColumns(new_view::Columns columns, unsigned left, unsigned right,
                         const char* leftCase, const char* rightCase)
{
    check_eq_int(columns.left, left, leftCase);
    check_eq_int(columns.right, right, rightCase);
}

int main()
{
    constexpr unsigned width = 1000;
    const auto straight = camera(0.0), left = camera(15.0), right = camera(-15.0);
    const unsigned turnColumns = width * (1.0 - std::tan(30.0 * std::numbers::pi / 180.0)) / 2.0;
    new_view::CameraRing ring;
    for (int i = 0; i < 3; i++) ring.push(straight);
    checkColumns(ring.columns(left, width), 0, 0, "three frames give no left strip",
                 "three frames give no right strip");
    ring.push(straight);
    checkColumns(ring.columns(straight, width), 0, 0, "a still camera has no left strip",
                 "a still camera has no right strip");
    checkColumns(ring.columns(left, width), turnColumns, 0, "turning left exposes left columns",
                 "turning left exposes no right columns");
    checkColumns(ring.columns(right, width), 0, turnColumns, "turning right exposes no left columns",
                 "turning right exposes right columns");
    checkColumns(ring.columns(camera(0.01), width), 0, 0, "a subpixel turn has no left strip",
                 "a subpixel turn has no right strip");
    const auto past = ring.columns(camera(180.0), width);
    check_eq_int(past.left + past.right, width, "turning past the old view exposes exactly the whole picture");

    auto invalid = left;
    invalid.right[1] = std::numeric_limits<float>::quiet_NaN();
    checkColumns(ring.columns(invalid, width), 0, 0, "NaN current camera gives no left strip",
                 "NaN current camera gives no right strip");
    checkColumns(ring.columns({}, width), 0, 0, "zero camera gives no left strip",
                 "zero camera gives no right strip");
    checkColumns(ring.columns(left, 0), 0, 0, "zero width gives no left strip",
                 "zero width gives no right strip");

    ring.push(left);
    checkColumns(ring.columns(left, width), turnColumns, 0, "the ring compares with the oldest camera",
                 "the oldest camera leaves no right strip");
    for (int i = 0; i < 3; i++) ring.push(left);
    checkColumns(ring.columns(left, width), 0, 0, "four pushes replace the oldest left edge",
                 "four pushes replace the oldest right edge");
    ring.reset();
    checkColumns(ring.columns(right, width), 0, 0, "reset clears the left strip",
                 "reset clears the right strip");
    ring.push(invalid);
    for (int i = 0; i < 3; i++) ring.push(straight);
    checkColumns(ring.columns(left, width), 0, 0, "NaN old camera gives no left strip",
                 "NaN old camera gives no right strip");

    check_eq_int(new_view::sampleCount(0, width), 4, "an empty strip uses four samples");
    check_eq_int(new_view::sampleCount(100, width), 16, "a tenth of the view uses sixteen samples");
    check_eq_int(new_view::sampleCount(200, width), 16, "a fifth of the view uses sixteen samples");
    check_eq_int(new_view::sampleCount(500, width), 8, "half the view uses eight samples");
    check_eq_int(new_view::sampleCount(width, width), 6, "the whole view uses six samples");
    check_eq_int(new_view::sampleCount(0, 0), 4, "zero width uses four samples");
    return check_summary("new_view_test");
}
