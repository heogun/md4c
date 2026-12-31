/*
 * MD4C: Markdown parser for C
 * (https://github.com/mity/md4c)
 *
 * Copyright (c) 2016-2026 Martin Mitáš
 *
 * Permission is hereby granted, free of charge, to any person obtaining a
 * copy of this software and associated documentation files (the "Software"),
 * to deal in the Software without restriction, including without limitation
 * the rights to use, copy, modify, merge, publish, distribute, sublicense,
 * and/or sell copies of the Software, and to permit persons to whom the
 * Software is furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS
 * OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
 * FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS
 * IN THE SOFTWARE.
 */

#ifndef MD4C_HTML_H
#define MD4C_HTML_H

#include "md4c.h"

#ifdef __cplusplus
    extern "C" {
#endif


/* md_parse()의 진단 메시지를 표준 오류로 내보낸다. */
#define MD_HTML_FLAG_DEBUG                  0x0001
/* 엔티티를 유니코드 문자로 풀지 않고 입력 표기를 유지한다. */
#define MD_HTML_FLAG_VERBATIM_ENTITIES      0x0002
/* 입력 시작의 UTF-8 바이트 순서 표시(BOM)를 건너뛴다. */
#define MD_HTML_FLAG_SKIP_UTF8_BOM          0x0004
/* 빈 요소 등을 XHTML 문법으로 출력한다. */
#define MD_HTML_FLAG_XHTML                  0x0008


/* 마크다운을 HTML의 <body> 안에 들어갈 내용으로 변환한다. 완전한 문서가 필요하면
 * 호출자가 앞뒤에 문서의 시작과 끝을 붙인다.
 * input과 input_size로 원문과 길이를 지정한다. HTML이 만들어질 때마다 process_output()에
 * 조각과 길이, userdata를 전달한다. 콜백에서는 파일에 바로 쓰거나 버퍼에 이어 붙이면
 * 된다.
 * parser_flags는 md4c.h의 파서 옵션, renderer_flags는 위 MD_HTML_FLAG_ 계열의 출력
 * 옵션이다. 성공하면 0, 파싱에 실패하면 -1을 반환한다. */
int md_html(const MD_CHAR* input, MD_SIZE input_size,
            void (*process_output)(const MD_CHAR*, MD_SIZE, void*),
            void* userdata, unsigned parser_flags, unsigned renderer_flags);


#ifdef __cplusplus
    }  /* extern "C" { */
#endif

#endif  /* MD4C_HTML_H */
