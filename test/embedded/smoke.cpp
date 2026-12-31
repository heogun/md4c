/* ESP-IDF, PlatformIO, Arduino 환경에서 라이브러리를 빌드하고 연결할 수 있는지 확인하는
 * 최소 예제다. */
#include <string.h>

#if defined(ARDUINO)
#include <Arduino.h>
#else
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#endif

#include "md4c.h"
#include "md4c-html.h"

/* 빌드와 링크만 확인하므로 생성된 HTML 조각은 보관하지 않는다. */
static void process_output(const MD_CHAR* chunk, MD_SIZE size, void* userdata)
{
    (void)chunk;
    (void)size;
    (void)userdata;
}

/* 제목 한 줄을 변환해 파서와 HTML 렌더러를 함께 참조한다. */
static void parse_smoke(void)
{
    const char* src = "# Hello md4c\n";
    int ret = md_html(src, (MD_SIZE)strlen(src), process_output, NULL,
                      MD_DIALECT_COMMONMARK, 0);

    if(ret < 0) {
        /* CI에서는 실행하지 않지만 실제로 호출할 경우 변환 실패 시 이곳에서 멈춘다. */
        while(1) {
        }
    }
}

/* Arduino는 setup()에서 한 번 호출하고 ESP-IDF는 app_main()에서 같은 검사를 수행한다. */
#if defined(ARDUINO)
void setup()
{
    parse_smoke();
}

void loop()
{
    delay(1000);
}
#else
extern "C" void app_main(void)
{
    parse_smoke();

    vTaskDelay(pdMS_TO_TICKS(1000));
}
#endif