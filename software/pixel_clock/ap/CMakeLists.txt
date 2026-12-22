armino_component_register(SRCS "ap_main.c" "clock_net.c" "portal.c" "canvas.c" "weather.c"
                          INCLUDE_DIRS "."
                          PRIV_REQUIRES bk_wifi bk_event bk_netif lwip_intf_v2_1 easy_flash psa_mbedtls)
