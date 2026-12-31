/*
 * C Reusables
 * <https://github.com/mity/c-reusables>
 *
 * Copyright (c) 2017 Martin Mitáš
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

#ifndef CRE_CMDLINE_H
#define CRE_CMDLINE_H

#ifdef __cplusplus
extern "C" {
#endif


/* 긴 옵션에 선택적으로 인자를 붙일 수 있다. */
#define CMDLINE_OPTFLAG_OPTIONALARG     0x0001

/* 인자가 반드시 필요하다. 이 플래그가 있는 짧은 옵션은 '-abc'처럼 묶을 수 없다. */
#define CMDLINE_OPTFLAG_REQUIREDARG     0x0002

/* 컴파일러 옵션처럼 이름 바로 뒤에 인자를 붙일 수 있게 한다. shortname은 무시하며
 * longname이 입력 토큰의 접두사와 일치해야 한다. '--'를 자동으로 붙이지 않으므로 필요한
 * 하이픈까지 이름에 적는다.
 * 인자는 필수지만 등호는 쓰지 않는다. 예를 들어 '-DDEBUG=0'에서 '-D' 뒤의 'DEBUG=0'이
 * 인자다. '-Isrc/include'와 '-I src/include'는 같은 뜻이다. */
#define CMDLINE_OPTFLAG_COMPILERLIKE    0x0004


/* 아래 값은 일반 인자와 오류를 콜백에 알릴 때 쓰는 예약 번호다. 사용자 옵션의 id로
 * 지정하지 않는다. */
#define CMDLINE_OPTID_NONE              0
#define CMDLINE_OPTID_UNKNOWN           (-0x7fffffff + 0)
#define CMDLINE_OPTID_MISSINGARG        (-0x7fffffff + 1)
#define CMDLINE_OPTID_BOGUSARG          (-0x7fffffff + 2)


typedef struct CMDLINE_OPTION {
    char shortname;         /* 한 글자짜리 짧은 이름. 없으면 0 */
    const char* longname;   /* '--' 뒤의 긴 이름. 없으면 NULL */
    int id;                 /* 콜백에서 옵션을 구별할 번호. 0은 배열의 끝 */
    unsigned flags;         /* CMDLINE_OPTFLAG_ 플래그 조합 */
} CMDLINE_OPTION;


/* 프로그램 이름인 argv[0]을 제외하고 명령행을 읽는다. options 배열은 id가 0인 항목으로
 * 끝나야 한다.
 * 옵션마다 callback(id, arg, userdata)를 호출한다. id는 등록한 번호, arg는 인자 문자열
 * 또는 NULL, userdata는 호출자가 넘긴 값이다.
 * CMDLINE_OPTID_NONE은 파일 경로처럼 옵션에 속하지 않는 위치 인자를 뜻한다. UNKNOWN은
 * 등록되지 않은 옵션, MISSINGARG는 필수 인자 누락, BOGUSARG는 인자를 받지 않는 옵션에
 * 인자를 준 경우다. 오류를 일으킨 옵션은 arg로 확인한다.
 * 끝까지 읽으면 0을 반환한다. 콜백이 0 이외의 값을 반환하면 즉시 중단하고 그 값을
 * 호출자에게 전달한다. */

int cmdline_read(const CMDLINE_OPTION* options, int argc, char** argv,
        int (*callback)(int /*id*/, const char* /*arg*/, void* /*userdata*/),
        void* userdata);


#ifdef __cplusplus
}  /* extern "C" { */
#endif

#endif  /* CRE_CMDLINE_H */
