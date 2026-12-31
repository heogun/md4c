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

#ifndef MD4C_H
#define MD4C_H

/* md_parse()에 입력과 MD_PARSER를 넘기면 블록, 인라인 요소, 텍스트가 원문 순서대로
 * 콜백에 전달된다. 각 열거형과 이름이 대응하는 DETAIL 구조체에 부가 정보가 담긴다. */
#ifdef __cplusplus
    extern "C" {
#endif

#if defined MD4C_USE_UTF16
    /* Windows용 UTF-16 모드는 라이브러리를 빌드할 때와 이 헤더를 포함하는 쪽 모두에서
     * MD4C_USE_UTF16을 정의해야 문자 타입이 일치한다. */
    #ifdef _WIN32
        #include <windows.h>
        typedef WCHAR       MD_CHAR;
    #else
        #error MD4C_USE_UTF16 is only supported on Windows.
    #endif
#else
    typedef char            MD_CHAR;
#endif

/* 길이와 위치는 MD_CHAR 단위다. 기본 UTF-8 빌드에서 '한'은 한 글자지만 3바이트를
 * 차지한다. */
typedef unsigned MD_SIZE;
typedef unsigned MD_OFFSET;


/* 블록은 문단이나 목록 항목처럼 문서의 계층을 이루는 단위다. */
typedef enum MD_BLOCKTYPE {
    /* 문서 전체를 감싸는 최상위 블록. HTML의 <body> 내용에 해당한다. */
    MD_BLOCK_DOC = 0,

    /* 인용문 <blockquote> */
    MD_BLOCK_QUOTE,

    /* 순서 없는 목록 <ul>. 기호와 문단 처리 방식은 MD_BLOCK_UL_DETAIL에 담긴다. */
    MD_BLOCK_UL,

    /* 순서 있는 목록 <ol>. 시작 번호 등은 MD_BLOCK_OL_DETAIL을 본다. */
    MD_BLOCK_OL,

    /* 목록 항목 <li>. 할 일 표시 정보는 MD_BLOCK_LI_DETAIL에 담긴다. */
    MD_BLOCK_LI,

    /* 가로 구분선 <hr> */
    MD_BLOCK_HR,

    /* 제목 <h1>~<h6>. 수준은 MD_BLOCK_H_DETAIL에서 확인한다. */
    MD_BLOCK_H,

    /* 코드 블록 <pre><code>. MD_BLOCK_CODE_DETAIL에 언어와 설명이 담긴다. 줄바꿈은
     * MD_TEXT_BR 대신 텍스트 안의 줄바꿈 문자로 전달된다. */
    MD_BLOCK_CODE,

    /* 원문 HTML 블록이다. 별도의 태그를 뜻하지 않으며 내용 자체가 HTML이다. */
    MD_BLOCK_HTML,

    /* 문단 <p> */
    MD_BLOCK_P,

    /* MD_FLAG_TABLES로 활성화하는 표와 그 하위 블록이다. 표 전체는
     * MD_BLOCK_TABLE_DETAIL, 머리글 셀과 본문 셀은 MD_BLOCK_TD_DETAIL을 받는다. */
    MD_BLOCK_TABLE,
    MD_BLOCK_THEAD,
    MD_BLOCK_TBODY,
    MD_BLOCK_TR,
    MD_BLOCK_TH,
    MD_BLOCK_TD,

    /* 각주 옵션(MD_FLAG_FOOTNOTES)을 켜면 실제 인용된 각주를 문서 끝에서 한데 묶는다.
     * detail은 NULL이다. */
    MD_BLOCK_FOOTNOTE_DEF_SECTION,

    /* 문서 끝에 표시할 각주 한 항목이다. MD_BLOCK_FOOTNOTE_DEF_DETAIL에 번호와 인용 횟수
     * 등이 담긴다. */
    MD_BLOCK_FOOTNOTE_DEF,

    /* MD_FLAG_ADMONITIONS를 켰을 때 인식하는 알림 블록이다. 유형은
     * MD_BLOCK_ADMONITION_DETAIL에 담긴다. */
    MD_BLOCK_ADMONITION,

    /* MD_FLAG_PRESERVEBLANKLINES를 켜면 연속된 빈 줄을 본문 없는 블록으로 알린다. 줄
     * 수는 MD_BLOCK_BLANK_DETAIL에 담긴다. */
    MD_BLOCK_BLANK
} MD_BLOCKTYPE;

/* 인라인 요소는 본문 안에서 강조나 링크처럼 의미가 같은 구간을 묶는다. 요소 안에 다른
 * 요소와 텍스트가 들어갈 수 있다. */
typedef enum MD_SPANTYPE {
    /* 강조 <em> */
    MD_SPAN_EM,

    /* 강한 강조 <strong> */
    MD_SPAN_STRONG,

    /* 링크 <a>. 주소와 제목은 MD_SPAN_A_DETAIL로 전달된다. */
    MD_SPAN_A,

    /* 이미지 <img>. 주소와 제목은 MD_SPAN_IMG_DETAIL에 담긴다. 설명 안에 강조나 이미지가
     * 중첩될 수 있으므로 HTML의 alt 속성으로 변환할 때는 렌더러가 텍스트만 추려야 한다. */
    MD_SPAN_IMG,

    /* 인라인 코드 <code> */
    MD_SPAN_CODE,

    /* MD_FLAG_INSERT를 켜면 ++삽입++을 <ins>로 표시한다. */
    MD_SPAN_INS,

    /* MD_FLAG_STRIKETHROUGH를 켜면 취소선 <del>을 인식한다. */
    MD_SPAN_DEL,

    /* MD_FLAG_LATEXMATHSPANS를 켜면 '$'는 인라인 수식, '$$'는 별도 표시 수식의 경계가
     * 된다. */
    MD_SPAN_LATEXMATH,
    MD_SPAN_LATEXMATH_DISPLAY,

    /* MD_FLAG_WIKILINKS를 켜면 [[목적지]] 형식의 위키 링크를 인식한다. */
    MD_SPAN_WIKILINK,

    /* MD_FLAG_UNDERLINE을 켜면 밑줄 기호를 <u>에 사용한다. */
    MD_SPAN_U,

    /* MD_FLAG_SPOILERS를 켜면 ||숨길 내용||을 스포일러로 구분한다. */
    MD_SPAN_SPOILER,

    /* MD_FLAG_SUPERSCRIPTS를 켜면 ^위 첨자^를 <sup>로 표시한다. */
    MD_SPAN_SUPERSCRIPT,

    /* MD_FLAG_SUBSCRIPTS를 켜면 ~아래 첨자~를 <sub>로 표시한다. */
    MD_SPAN_SUBSCRIPT,

    /* MD_FLAG_FOOTNOTES를 켜면 [^이름]을 각주 참조로 처리한다. 별도 본문 없이 시작과
     * 종료가 이어지며 정보는 MD_SPAN_FOOTNOTE_REF_DETAIL로 전달된다. */
    MD_SPAN_FOOTNOTE_REF,

    /* MD_FLAG_HIGHLIGHT를 켜면 ==눈에 띄는 부분==을 <mark>로 표시한다. */
    MD_SPAN_MARK
} MD_SPANTYPE;

/* text() 콜백이 받는 본문 조각의 종류다. */
typedef enum MD_TEXTTYPE {
    /* 별도 해석이 필요 없는 일반 텍스트 */
    MD_TEXT_NORMAL = 0,

    /* 원문에 포함된 NUL이다. CommonMark에서 요구하는 대체 문자 U+FFFD로 바꿀 수 있도록
     * 따로 전달한다. */
    MD_TEXT_NULLCHAR,

    /* 코드와 HTML 블록에서는 줄바꿈이 텍스트 자체에 포함되므로 아래 두 이벤트를 보내지
     * 않는다. */
    MD_TEXT_BR,         /* 강제 줄바꿈 <br> */
    MD_TEXT_SOFTBR,     /* 원문 줄만 바뀌는 일반 줄바꿈 */

    /* 문자 참조는 '&nbsp;', '&#1234;', '&#x12AB;'처럼 원문 그대로 전달한다. 이름은
     * 영문자로 시작하는 2~48자의 영숫자면 인식한다. 실제 존재하는 이름인지 확인하고 대응
     * 문자로 바꾸는 일은 렌더러가 맡는다. */
    MD_TEXT_ENTITY,

    /* 코드 블록 또는 인라인 코드의 텍스트다. 코드 블록의 들여쓰기와 줄바꿈은 텍스트에
     * 포함된다. */
    MD_TEXT_CODE,

    /* HTML 원문이다. HTML 블록의 줄바꿈도 별도의 줄바꿈 콜백 없이 여기에 포함된다. */
    MD_TEXT_HTML,

    /* 수식 안의 텍스트다. 인라인 코드와 같은 방식으로 처리한다. */
    MD_TEXT_LATEXMATH
} MD_TEXTTYPE;


/* 표의 각 열에 지정된 정렬 방식 */
typedef enum MD_ALIGN {
    MD_ALIGN_DEFAULT = 0,   /* 정렬을 따로 지정하지 않음 */
    MD_ALIGN_LEFT,
    MD_ALIGN_CENTER,
    MD_ALIGN_RIGHT
} MD_ALIGN;


/* MD_ATTRIBUTE는 일반 본문과 별도로 전달하는 주소나 제목을 담는다. 속성 안에도 엔티티나
 * NUL이 있을 수 있으므로 조각의 종류와 경계를 함께 제공한다.
 * 예를 들어 ![설명](image.png 'foo &quot; bar')의 설명은 text()가 받지만 제목은
 * MD_SPAN_IMG_DETAIL의 title로 전달된다. 제목을 나누면 다음과 같다.
 * [0, 4)    "foo "   MD_TEXT_NORMAL
 * [4, 10)   "&quot;" MD_TEXT_ENTITY
 * [10, 14)  " bar"   MD_TEXT_NORMAL
 * i번째 조각은 substr_offsets[i]에서 시작해 substr_offsets[i+1] 직전에 끝난다. 첫 위치는
 * 항상 0이고 마지막 경계는 size다. 조각의 종류는 현재 MD_TEXT_NORMAL, MD_TEXT_ENTITY,
 * MD_TEXT_NULLCHAR 중 하나다. */
typedef struct MD_ATTRIBUTE {
    const MD_CHAR* text;
    MD_SIZE size;
    const MD_TEXTTYPE* substr_types;
    const MD_OFFSET* substr_offsets;
} MD_ATTRIBUTE;


/* 순서 없는 목록(MD_BLOCK_UL)의 상세 정보 */
typedef struct MD_BLOCK_UL_DETAIL {
    int is_tight;               /* 촘촘한 목록은 0 이외의 값, 느슨한 목록은 0 */
    MD_CHAR mark;               /* 원문에 쓰인 글머리 기호 '-', '+', '*' */
} MD_BLOCK_UL_DETAIL;

/* 순서 있는 목록(MD_BLOCK_OL)의 상세 정보 */
typedef struct MD_BLOCK_OL_DETAIL {
    unsigned start;             /* 첫 항목의 번호 */
    int is_tight;               /* 촘촘한 목록은 0 이외의 값, 느슨한 목록은 0 */
    MD_CHAR mark_delimiter;     /* 번호 뒤의 구분자 '.' 또는 ')' */
} MD_BLOCK_OL_DETAIL;

/* 목록 항목(MD_BLOCK_LI)의 상세 정보 */
typedef struct MD_BLOCK_LI_DETAIL {
    int is_task;                /* MD_FLAG_TASKLISTS를 켜야 할 일 항목이 될 수 있다. */
    MD_CHAR task_mark;          /* 할 일일 때만 유효한 'x', 'X' 또는 공백 */
    MD_OFFSET task_mark_offset; /* 할 일일 때 대괄호 사이 문자의 원문 위치 */
} MD_BLOCK_LI_DETAIL;

/* 제목(MD_BLOCK_H)의 상세 정보 */
typedef struct MD_BLOCK_H_DETAIL {
    unsigned level;             /* 제목 수준은 1~6 */
} MD_BLOCK_H_DETAIL;

/* 코드 블록(MD_BLOCK_CODE)의 상세 정보 */
typedef struct MD_BLOCK_CODE_DETAIL {
    /* info는 울타리 뒤의 설명 전체, lang은 그중 첫 단어다. */
    MD_ATTRIBUTE info;
    MD_ATTRIBUTE lang;
    MD_CHAR fence_char;         /* 울타리 기호. 들여쓰기 코드라면 0 */
} MD_BLOCK_CODE_DETAIL;

/* 표(MD_BLOCK_TABLE)의 크기 */
typedef struct MD_BLOCK_TABLE_DETAIL {
    unsigned col_count;         /* 열 수 */
    unsigned head_row_count;    /* 머리글 행 수. 현재는 항상 1 */
    unsigned body_row_count;    /* 본문 행 수 */
} MD_BLOCK_TABLE_DETAIL;

/* 머리글 셀(MD_BLOCK_TH)과 본문 셀(MD_BLOCK_TD)의 정렬 정보 */
typedef struct MD_BLOCK_TD_DETAIL {
    MD_ALIGN align;
} MD_BLOCK_TD_DETAIL;

/* 알림 블록(MD_BLOCK_ADMONITION)의 상세 정보 */
typedef struct MD_BLOCK_ADMONITION_DETAIL {
    MD_ATTRIBUTE type;          /* note, tip, important, warning, caution 중 하나 */
} MD_BLOCK_ADMONITION_DETAIL;

/* 링크(MD_SPAN_A)의 상세 정보 */
typedef struct MD_SPAN_A_DETAIL {
    MD_ATTRIBUTE href;
    MD_ATTRIBUTE title;
    int is_autolink;            /* 자동 링크이면 0 이외의 값 */
} MD_SPAN_A_DETAIL;

/* 이미지(MD_SPAN_IMG)의 주소와 제목. 설명은 별도의 본문 콜백으로 받는다. */
typedef struct MD_SPAN_IMG_DETAIL {
    MD_ATTRIBUTE src;
    MD_ATTRIBUTE title;
} MD_SPAN_IMG_DETAIL;

/* 위키 링크(MD_SPAN_WIKILINK)의 목적지 */
typedef struct MD_SPAN_WIKILINK {
    MD_ATTRIBUTE target;
} MD_SPAN_WIKILINK_DETAIL;

/* 각주 참조(MD_SPAN_FOOTNOTE_REF)의 상세 정보. 같은 각주를 두 번 인용하면 id는 같고
 * ref_id만 달라진다. */
typedef struct MD_SPAN_FOOTNOTE_REF_DETAIL {
    unsigned int id;            /* 처음 인용한 순서로 1부터 매긴 각주 번호 */
    unsigned int ref_id;        /* 같은 각주를 몇 번째로 인용했는지 나타내는 번호 */
    MD_ATTRIBUTE label;         /* 원래 레이블. 예를 들어 "1" 또는 "note" */
} MD_SPAN_FOOTNOTE_REF_DETAIL;

/* 문서 끝의 각주 정의(MD_BLOCK_FOOTNOTE_DEF)에 전달되는 정보 */
typedef struct MD_BLOCK_FOOTNOTE_DEF_DETAIL {
    unsigned int id;            /* 1부터 시작하는 각주 번호 */
    unsigned int ref_count;     /* 해당 각주가 인용된 횟수 */
    MD_ATTRIBUTE label;         /* 각주의 원래 레이블 */
} MD_BLOCK_FOOTNOTE_DEF_DETAIL;

/* 보존한 빈 줄 묶음(MD_BLOCK_BLANK)의 상세 정보 */
typedef struct MD_BLOCK_BLANK_DETAIL {
    unsigned line_count;        /* 블록을 구분하는 연속된 빈 줄 수 */
} MD_BLOCK_BLANK_DETAIL;

/* flags가 0이면 CommonMark 규칙을 적용한다. 필요한 확장이나 동작 변경을 비트 OR 연산으로
 * 조합한다. */
#define MD_FLAG_COLLAPSEWHITESPACE          0x1      /* 일반 텍스트의 연속 공백 등을 한 칸으로 줄인다. */
#define MD_FLAG_PERMISSIVEATXHEADERS        0x2      /* '###제목'처럼 공백 없는 제목도 허용한다. */
#define MD_FLAG_PERMISSIVEURLAUTOLINKS      0x4      /* 꺾쇠괄호 없는 URL을 자동 링크로 인식한다. */
#define MD_FLAG_PERMISSIVEEMAILAUTOLINKS    0x8      /* 꺾쇠괄호와 mailto:가 없는 이메일도 인식한다. */
#define MD_FLAG_NOINDENTEDCODEBLOCKS        0x10     /* 코드 블록은 울타리 방식만 허용한다. */
#define MD_FLAG_NOHTMLBLOCKS                0x20     /* HTML 블록을 해석하지 않는다. */
#define MD_FLAG_NOHTMLSPANS                 0x40     /* 인라인 HTML을 해석하지 않는다. */
#define MD_FLAG_TABLES                      0x100    /* 표를 인식한다. */
#define MD_FLAG_STRIKETHROUGH               0x200    /* 취소선을 인식한다. */
#define MD_FLAG_PERMISSIVEWWWAUTOLINKS      0x400    /* 스킴 없이 www.로 시작하는 주소도 인식한다. */
#define MD_FLAG_TASKLISTS                   0x800    /* 할 일 목록을 인식한다. */
#define MD_FLAG_LATEXMATHSPANS              0x1000   /* '$'와 '$$'로 감싼 LaTeX 수식을 인식한다. */
#define MD_FLAG_WIKILINKS                   0x2000   /* 위키 링크를 인식한다. */
#define MD_FLAG_UNDERLINE                   0x4000   /* '_'를 강조 대신 밑줄에 쓴다. */
#define MD_FLAG_HARD_SOFT_BREAKS            0x8000   /* 일반 줄바꿈도 강제 줄바꿈으로 보낸다. */
#define MD_FLAG_SPOILERS                    0x10000  /* ||숨길 내용||을 스포일러로 구분한다. */
#define MD_FLAG_SUPERSCRIPTS                0x20000  /* ^위 첨자^를 인식한다. */
#define MD_FLAG_SUBSCRIPTS                  0x40000  /* ~아래 첨자~를 인식한다. */
#define MD_FLAG_ADMONITIONS                 0x80000  /* 알림 블록을 인식한다. */
#define MD_FLAG_FOOTNOTES                   0x100000 /* [^이름] 형식의 각주를 인식한다. */
#define MD_FLAG_HIGHLIGHT                   0x200000 /* ==하이라이트==를 인식한다. */
#define MD_FLAG_PRESERVEBLANKLINES          0x400000 /* 연속된 빈 줄을 MD_BLOCK_BLANK로 알린다. */
#define MD_FLAG_INSERT                      0x800000 /* ++삽입++을 인식한다. */

#define MD_FLAG_PERMISSIVEAUTOLINKS         (MD_FLAG_PERMISSIVEEMAILAUTOLINKS | MD_FLAG_PERMISSIVEURLAUTOLINKS | MD_FLAG_PERMISSIVEWWWAUTOLINKS)
#define MD_FLAG_NOHTML                      (MD_FLAG_NOHTMLBLOCKS | MD_FLAG_NOHTMLSPANS)

/* 자주 쓰는 마크다운 문법별로 확장 플래그를 묶었다. 해당 문법의 일부만 지원할 수 있으며
 * 새 확장이 추가되면 묶음의 값도 달라질 수 있다. */
#define MD_DIALECT_COMMONMARK               0
#define MD_DIALECT_GITHUB                   (MD_FLAG_PERMISSIVEAUTOLINKS | MD_FLAG_TABLES | MD_FLAG_STRIKETHROUGH | MD_FLAG_TASKLISTS | MD_FLAG_ADMONITIONS | MD_FLAG_FOOTNOTES)

/* 파서 설정과 이벤트를 받을 함수 포인터를 한데 모은다. */
typedef struct MD_PARSER {
    /* 향후 호환성을 위한 예약 필드다. 반드시 0으로 둔다. */
    unsigned abi_version;

    /* MD_FLAG_ 계열 옵션을 조합한 비트 마스크다. */
    unsigned flags;

    /* 블록과 인라인 요소에 들어갈 때 enter, 나올 때 leave를 호출한다. type에 맞는 상세
     * 구조체가 있으면 detail이 해당 구조체를 가리킨다. 마지막 인자 userdata는
     * md_parse()에 넘긴 값 그대로다.
     * 문자열은 NUL로 끝난다는 보장이 없으므로 전달받은 길이만큼만 읽는다. 콜백이 끝난
     * 뒤에도 필요한 상세 정보나 문자열은 그 안에서 복사해 둔다.
     * 계속하려면 0을 반환한다. 렌더링 콜백이 0 이외의 값을 반환하면 파싱을 중단한다. */
    int (*enter_block)(MD_BLOCKTYPE /*type*/, void* /*detail*/, void* /*userdata*/);
    int (*leave_block)(MD_BLOCKTYPE /*type*/, void* /*detail*/, void* /*userdata*/);

    int (*enter_span)(MD_SPANTYPE /*type*/, void* /*detail*/, void* /*userdata*/);
    int (*leave_span)(MD_SPANTYPE /*type*/, void* /*detail*/, void* /*userdata*/);

    int (*text)(MD_TEXTTYPE /*type*/, const MD_CHAR* /*text*/, MD_SIZE /*size*/, void* /*userdata*/);

    /* 선택적인 개발자용 진단 콜백이다. 필요 없으면 NULL로 둔다. 메시지는 문제 원인을
     * 조사하기 위한 것이므로 최종 사용자에게 그대로 표시하기에는 적합하지 않다. */
    void (*debug_log)(const char* /*msg*/, void* /*userdata*/);

    /* 예약된 함수 포인터다. NULL로 둔다. */
    void (*syntax)(void);
} MD_PARSER;


/* 이전 코드와의 호환성을 위한 이름이다. 새 코드에서는 MD_PARSER를 쓴다. */
typedef MD_PARSER MD_RENDERER;


/* text에서 MD_CHAR 단위로 size만큼 읽어 마크다운 문서를 분석한다. 호출자는 parser에
 * 등록한 콜백으로 내용을 화면에 그리거나 다른 형식으로 변환할 수 있다.
 * 성공하면 0, 메모리 할당 실패 등 내부 오류가 발생하면 -1을 반환한다. 콜백이 파싱을
 * 중단하면 그 콜백이 반환한 값을 그대로 돌려준다. */
int md_parse(const MD_CHAR* text, MD_SIZE size, const MD_PARSER* parser, void* userdata);


#ifdef __cplusplus
    }  /* extern "C" { */
#endif

#endif  /* MD4C_H */
