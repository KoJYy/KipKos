#include "aturan.h"

bool kipas_putuskan(int suhu_x10)
{
    return suhu_x10 >= 300;  // >=30.0C nyala, <30.0C mati (DHT11 bilangan bulat)
}
