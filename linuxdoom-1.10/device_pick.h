// device_pick.h — DOOM-0225: which Vulkan device the 3D renderer opens.
//
// The renderer needs a device that can draw to the window and that passes
// DeviceCanRun3D (r_vulkan.cpp). RB_VulkanProbe offers the 3D tiers when any
// device passes DeviceCanRun3D, whether or not it can present, so the picker
// must not stop at the first device that can present: that one may lack the
// features another device has.
//
// The rule is here, not inline in r_vulkan.cpp, so tests/device_pick_test.cpp
// can hold it against multi-GPU cases no development machine has.
#ifndef DEVICE_PICK_H
#define DEVICE_PICK_H

// One entry per enumerated device, in enumeration order.
typedef struct
{
    unsigned char	present;	// has a queue family that can draw to the window
    unsigned char	bindless;	// passes DeviceCanRun3D: every feature the 3D renderer needs
    unsigned char	rt;		// passes DeviceHasRT: the ray-tracing extensions and their features
} rb_devcaps_t;

// The index of the device to open, or -1 when none can present.
//   1. the first that can present, has bindless and has ray tracing;
//   2. else the first that can present and has bindless;
//   3. else the first that can present, so the caller can name what it lacks.
static inline int RB_PickDevice (const rb_devcaps_t* d, int n)
{
    int	i, usable = -1, presenting = -1;

    for (i = 0; i < n; i++)
    {
	if (!d[i].present)
	    continue;
	if (presenting < 0)
	    presenting = i;
	if (!d[i].bindless)
	    continue;
	if (usable < 0)
	    usable = i;
	if (d[i].rt)
	    return i;
    }
    return usable >= 0 ? usable : presenting;
}

#endif // DEVICE_PICK_H
