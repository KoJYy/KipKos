idf_component_register(SRCS "main.c" "app_status.c" "aturan.c" "alarm.c"
                    "dht11.c" "relay.c" "task_buzzer.c" "task_kipas.c"
                    "task_alarm.c" "wifi.c" "web.c"
                    "jadwal.c" "setelan.c"
                    INCLUDE_DIRS "."
                    REQUIRES esp8266 lwip tcpip_adapter nvs_flash pthread)