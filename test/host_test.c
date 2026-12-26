#include <assert.h>
#include <stdio.h>
#include "../main/aturan.h"
#include "../main/alarm.h"

int main(void)
{
    /* --- aturan kipas (dari KipKos, tidak diubah) --- */
    assert(kipas_putuskan(300) == true);   // tepat 30.0C -> ON
    assert(kipas_putuskan(299) == false);  // 29.9C -> OFF
    assert(kipas_putuskan(312) == true);
    assert(kipas_putuskan(0) == false);
    assert(kipas_putuskan(-50) == false);  // bacaan aneh negatif -> OFF

    /* --- validasi set jam --- */
    assert(alarm_set_valid(6, 30) == true);
    assert(alarm_set_valid(0, 0) == true);
    assert(alarm_set_valid(23, 59) == true);
    assert(alarm_set_valid(0, 59) == true);
    assert(alarm_set_valid(24, 0) == false);   // jam 24 tidak ada
    assert(alarm_set_valid(25, 99) == false);
    assert(alarm_set_valid(-1, 0) == false);   // atoi bisa bikin negatif dari "abc"
    assert(alarm_set_valid(6, 60) == false);   // menit 60 tidak ada
    assert(alarm_set_valid(6, -5) == false);

    /* --- trigger alarm --- */
    assert(alarm_perlu_bunyi(6, 30, 6, 30, false) == true);
    assert(alarm_perlu_bunyi(6, 30, 6, 30, true) == false);   // latch
    assert(alarm_perlu_bunyi(6, 31, 6, 30, false) == false);  // menit beda
    assert(alarm_perlu_bunyi(7, 30, 6, 30, false) == false);  // jam beda
    /* latch ter-reset -> bunyi lagi besok */
    assert(alarm_perlu_bunyi(6, 30, 6, 30, true) == false);
    assert(alarm_perlu_bunyi(6, 30, 6, 30, false) == true);

    printf("OK - aturan KipKos + alarm lulus\n");
    return 0;
}
