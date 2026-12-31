
#include <stdint.h>
#include <stdlib.h>
#include "md4c-html.h"


static void
process_output(const MD_CHAR* text, MD_SIZE size, void* userdata)
{
   /* 변환 결과를 따로 저장할 필요가 없어 출력 콜백은 아무 일도 하지 않는다. */
   return;
}

/* 테스트 입력에서 설정 부분과 문서 본문을 분리해 HTML 변환 함수에 넘긴다. */
int
LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    unsigned parser_flags, renderer_flags;

    /* 앞의 unsigned 두 개가 각각 파서와 렌더러 옵션이다. 이만큼의 데이터가 없으면
     * 처리하지 않는다. */
    if(size < 2 * sizeof(unsigned)) {
        return 0;
    }
    parser_flags = ((unsigned*)data)[0];
    renderer_flags = ((unsigned*)data)[1];
    data += 2 * sizeof(unsigned);
    size -= 2 * sizeof(unsigned);

    md_html(data, size, process_output, NULL, parser_flags, renderer_flags);
    return 0;
}
