#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

LOG_MODULE_REGISTER(chronoz_main, LOG_LEVEL_INF);

int main(void)
{
    LOG_INF("ChronoZ Booting...");
    while (1) {
        k_sleep(K_SECONDS(1));
    }
    return 0;
}
