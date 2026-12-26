#include "alarm.h"

bool alarm_set_valid(int jam, int menit)
{
    return jam >= 0 && jam < 24 && menit >= 0 && menit < 60;
}

bool alarm_perlu_bunyi(int jam_skrg, int menit_skrg,
                       int jam_set, int menit_set,
                       bool sudah_bunyi)
{
    if (sudah_bunyi) {
        return false;  // sudah bunyi di menit ini, jangan trigger berulang
    }
    return jam_skrg == jam_set && menit_skrg == menit_set;
}
