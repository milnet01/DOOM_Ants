// s_link_volume_test.cpp — the volume of a linked sound (S_LinkedVolume).
//
// A linked sound adds its own volume offset to the caller's volume. Below 1
// the sound is dropped: S_StartSoundAtVolume returns without playing it and
// S_UpdateSounds stops its channel. Above the sfx volume it is capped there.
#include "check_util.h"
#include "../s_link_volume.h"

int main ()
{
    const int	cap = 15;	// snd_SfxVolume at its menu maximum
    int		volume;

    volume = 8;
    check (S_LinkedVolume (-8, &volume, cap) == false, "a sum of 0 is not heard");
    check_eq_int (volume, 0, "a refused sum is left in *volume");

    volume = 8;
    check (S_LinkedVolume (-20, &volume, cap) == false, "a negative sum is not heard");
    check_eq_int (volume, -12, "a negative sum is left uncapped in *volume");

    volume = 8;
    check (S_LinkedVolume (-7, &volume, cap) == true, "a sum of exactly 1 is heard");
    check_eq_int (volume, 1, "a sum of 1 is kept");

    volume = 8;
    check (S_LinkedVolume (7, &volume, cap) == true, "a sum at the cap is heard");
    check_eq_int (volume, 15, "a sum at the cap is kept");

    volume = 8;
    check (S_LinkedVolume (8, &volume, cap) == true, "a sum above the cap is heard");
    check_eq_int (volume, 15, "a sum above the cap is cut to the cap");

    volume = 8;
    check (S_LinkedVolume (-3, &volume, cap) == true, "a negative offset leaving 1 or more is heard");
    check_eq_int (volume, 5, "a negative offset lowers the volume");

    // The cap is the sfx volume the player set, not a fixed 15.
    volume = 8;
    check (S_LinkedVolume (0, &volume, 3) == true, "a quiet sfx volume still hears the sound");
    check_eq_int (volume, 3, "the volume is cut to a lowered sfx volume");

    return check_summary ("s_link_volume_test");
}
