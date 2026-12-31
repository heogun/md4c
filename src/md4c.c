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

/* 처음 읽을 때는 파일 아래의 md_parse()와 md_process_doc()에서 시작한다. 블록 경계는
 * md_analyze_line()과 md_process_line()이, 블록 안의 문법은 md_analyze_inlines()와
 * md_process_inlines()가 맡는다. */
#include <limits.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "md4c.h"


/*********************************
 *** 파서의 공통 설정과 매크로 ***
 *********************************/

/* 빌드할 때 문자 인코딩을 지정하지 않으면 UTF-8로 읽는다. */
#if !defined MD4C_USE_ASCII && !defined MD4C_USE_UTF8 && !defined MD4C_USE_UTF16
    #define MD4C_USE_UTF8
#endif

/* UTF-16 빌드에서는 같은 리터럴 앞에 L을 붙여 와이드 문자로 만든다. */
#ifdef _T
    #undef _T
#endif
#if defined MD4C_USE_UTF16
    #define _T(x)           L##x
#else
    #define _T(x)           x
#endif

/* 배열 크기, 범위 비교 등 여러 단계에서 쓰는 짧은 연산을 모아 둔다. */
#define SIZEOF_ARRAY(a)     (sizeof(a) / sizeof((a)[0]))

#define STRINGIZE_(x)       #x
#define STRINGIZE(x)        STRINGIZE_(x)

#define MAX(a,b)            ((a) > (b) ? (a) : (b))
#define MIN(a,b)            ((a) < (b) ? (a) : (b))

#define MD_LOG(msg)                                                     \
    do {                                                                \
        if(ctx->parser.debug_log != NULL)                               \
            ctx->parser.debug_log((msg), ctx->userdata);                \
    } while(0)

#ifdef DEBUG
    #define MD_ASSERT(cond)                                             \
            do {                                                        \
                if(!(cond)) {                                           \
                    MD_LOG(__FILE__ ":" STRINGIZE(__LINE__) ": "        \
                           "Assertion '" STRINGIZE(cond) "' failed.");  \
                    exit(EXIT_FAILURE);                                 \
                }                                                       \
            } while(0)

    #define MD_UNREACHABLE()        MD_ASSERT(1 == 0)
#else
    #ifdef __GNUC__
        #define MD_ASSERT(cond)     do { if(!(cond)) __builtin_unreachable(); } while(0)
        #define MD_UNREACHABLE()    do { __builtin_unreachable(); } while(0)
    #elif defined _MSC_VER  &&  _MSC_VER > 120
        #define MD_ASSERT(cond)     do { __assume(cond); } while(0)
        #define MD_UNREACHABLE()    do { __assume(0); } while(0)
    #else
        #define MD_ASSERT(cond)     do {} while(0)
        #define MD_UNREACHABLE()    do {} while(0)
    #endif
#endif

/* switch에서 의도적으로 다음 case까지 실행하는 곳을 컴파일러에 알린다. */
#if defined __clang__ && __clang_major__ >= 12
    #define MD_FALLTHROUGH()        ;__attribute__((fallthrough))
#elif defined __GNUC__ && __GNUC__ >= 7
    #define MD_FALLTHROUGH()        ;__attribute__((fallthrough))
#else
    #define MD_FALLTHROUGH()        ((void)0)
#endif

/* 인터페이스상 필요하지만 여기서 쓰지 않는 매개변수의 경고를 막는다. */
#define MD_UNUSED(x)                ((void)(x))


/*****************************
 *** 파서 내부의 길이 제한 ***
 *****************************/

/* 인라인 코드를 여는 백틱은 32개까지만 추적한다. 길이가 다른 여는 기호마다 문서 끝까지
 * 짝을 찾으면 입력이 길어질수록 비교 횟수가 제곱으로 늘 수 있다. */
#define CODESPAN_MARK_MAXLEN    32


/*******************************
 *** 파싱 상태와 내부 자료형 ***
 *******************************/

/* 아래에서 자주 쓰는 문자, 길이, 위치 타입의 이름을 줄인다. */
#define CHAR    MD_CHAR
#define SZ      MD_SIZE
#define OFF     MD_OFFSET

typedef struct MD_MARK_tag MD_MARK;
typedef struct MD_BLOCK_tag MD_BLOCK;
typedef struct MD_CONTAINER_tag MD_CONTAINER;
typedef struct MD_REF_DEF_tag MD_REF_DEF;
typedef struct MD_FOOTNOTE_DEF_tag MD_FOOTNOTE_DEF;

/* 실제 구조체는 아래에서 MD_LINE과 함께 정의한다. */
typedef struct MD_LINE_tag MD_LINE;

typedef struct MD_LABEL_HASH_ENTRY_tag MD_LABEL_HASH_ENTRY;
struct MD_LABEL_HASH_ENTRY_tag {
    const CHAR* label;
    SZ label_size;
    unsigned hash;
};

typedef struct MD_LABEL_HASH_TABLE_tag MD_LABEL_HASH_TABLE;
struct MD_LABEL_HASH_TABLE_tag {
    /* 정의를 발견한 순서대로 한 배열에 보관한다. */
    union {
        void* defs;
        MD_REF_DEF* ref_defs;
        MD_FOOTNOTE_DEF* footnote_defs;
    };
    unsigned def_size;
    unsigned n_defs;
    unsigned alloc_defs;

    /* 해시 테이블의 항목은 위 defs 배열에 있는 정의를 가리킨다. */
    void** buckets;
    unsigned n_buckets;
};


/* 아직 짝을 찾지 못한 여는 기호를 종류별로 쌓는다. MD_MARK의 next가 같은 스택에 있는
 * 이전 후보를 가리킨다. */
typedef struct MD_MARKSTACK_tag MD_MARKSTACK;
struct MD_MARKSTACK_tag {
    int top;        /* 빈 스택은 -1 */
};

/* md_parse() 호출 한 번에 필요한 상태를 모은다. 입력 위치와 길이는 모두 MD_CHAR 단위로
 * 센다. */
typedef struct MD_CTX_tag MD_CTX;
struct MD_CTX_tag {
    /* 호출자가 넘긴 입력과 콜백 설정은 파싱 중에 바꾸지 않는다. */
    const CHAR* text;
    SZ size;
    MD_PARSER parser;
    void* userdata;

    /* 줄 끝을 빠르게 찾기 위해 미리 조사한 정보 */
    OFF cr_horizon;
    OFF lf_horizon;

    /* 여러 단계에서 재사용하고 필요할 때만 늘리는 임시 버퍼 */
    CHAR* buffer;
    unsigned alloc_buffer;

    /* 참조 링크의 레이블과 목적지 정의 */
    MD_LABEL_HASH_TABLE ref_def_hashtable;
    SZ max_ref_def_output;

    /* 각주 정의와 본문에서의 인용 순서 */
    MD_LABEL_HASH_TABLE footnote_hashtable;
    unsigned next_footnote_index;   /* 1부터 매기는 다음 각주 번호 */
    MD_FOOTNOTE_DEF** footnote_order;

    /* 인라인 기호의 짝은 블록마다 새로 찾는다. 배열은 다음 블록에서도 쓰도록 남겨 두어
     * 매번 메모리를 할당하는 비용을 줄인다. */
    MD_MARK* marks;
    int n_marks;
    int alloc_marks;

#if defined MD4C_USE_UTF16
    char mark_char_map[128];
#else
    char mark_char_map[256];
#endif

    /* 같은 기호라도 열기만 가능한지, 닫기도 가능한지에 따라 후보를 나눈다. */
    MD_MARKSTACK opener_stacks[20];
#define ASTERISK_OPENERS_oo_mod3_0      (ctx->opener_stacks[0])     /* 열기 전용 */
#define ASTERISK_OPENERS_oo_mod3_1      (ctx->opener_stacks[1])
#define ASTERISK_OPENERS_oo_mod3_2      (ctx->opener_stacks[2])
#define ASTERISK_OPENERS_oc_mod3_0      (ctx->opener_stacks[3])     /* 열기와 닫기 모두 가능 */
#define ASTERISK_OPENERS_oc_mod3_1      (ctx->opener_stacks[4])
#define ASTERISK_OPENERS_oc_mod3_2      (ctx->opener_stacks[5])
#define UNDERSCORE_OPENERS_oo_mod3_0    (ctx->opener_stacks[6])     /* 열기 전용 */
#define UNDERSCORE_OPENERS_oo_mod3_1    (ctx->opener_stacks[7])
#define UNDERSCORE_OPENERS_oo_mod3_2    (ctx->opener_stacks[8])
#define UNDERSCORE_OPENERS_oc_mod3_0    (ctx->opener_stacks[9])     /* 열기와 닫기 모두 가능 */
#define UNDERSCORE_OPENERS_oc_mod3_1    (ctx->opener_stacks[10])
#define UNDERSCORE_OPENERS_oc_mod3_2    (ctx->opener_stacks[11])
#define TILDE_OPENERS_1                 (ctx->opener_stacks[12])
#define TILDE_OPENERS_2                 (ctx->opener_stacks[13])
#define BRACKET_OPENERS                 (ctx->opener_stacks[14])
#define DOLLAR_OPENERS                  (ctx->opener_stacks[15])
#define PIPE_OPENERS                    (ctx->opener_stacks[16])
#define CARET_OPENERS                   (ctx->opener_stacks[17])
#define EQUAL_OPENERS                   (ctx->opener_stacks[18])
#define PLUS_OPENERS                    (ctx->opener_stacks[19])

    /* 인라인을 처리하면서 임시 메모리의 주소를 담은 더미 마크를 따로 연결한다. 블록을
     * 마칠 때 이 목록만 순회해 메모리를 해제한다. */
    MD_MARKSTACK ptr_stack;

    /* 표의 한 행에서 셀을 나누는 경계 */
    int n_table_cell_boundaries;
    int table_cell_boundaries_head;
    int table_cell_boundaries_tail;

    /* 링크의 여는 대괄호와 닫는 대괄호를 연결할 때 쓴다. */
    int unresolved_link_head;
    int unresolved_link_tail;

    /* HTML 종료 기호를 이미 찾아본 범위의 끝을 종류별로 기억한다. */
    OFF html_comment_horizon;
    OFF html_proc_instr_horizon;
    OFF html_decl_horizon;
    OFF html_cdata_horizon;

    /* 꺾쇠괄호가 없는 자동 링크의 끝을 이미 검사한 범위 */
    OFF permissive_autolink_tail_horizon;

    /* 블록마다 MD_BLOCK 바로 뒤에 소속된 줄 정보를 연달아 저장한다. 일반 블록에는
     * MD_LINE을, 공백을 보존해야 하는 HTML과 코드 블록에는 들여쓰기까지 기록한
     * MD_VERBATIMLINE을 쓴다. */
    void* block_bytes;
    MD_BLOCK* current_block;
    int n_block_bytes;
    int alloc_block_bytes;

    /* MD_FLAG_PRESERVEBLANKLINES가 켜졌을 때 아직 MD_BLOCK_BLANK로 전달하지 않은 빈 줄
     * 수 */
    unsigned n_blank_lines;

    /* 현재 열려 있는 인용문, 목록 등 바깥 블록의 중첩 상태 */
    MD_CONTAINER* containers;
    int n_containers;
    int alloc_containers;

    /* 들여쓰기 코드 블록으로 인정할 최소 칸 수 */
    unsigned code_indent_offset;

    /* 다음 줄을 판단할 때도 필요한 직전 줄의 정보 */
    SZ code_fence_length;   /* 닫는 울타리가 이 길이 이상이어야 한다. */
    int html_block_type;    /* 유형에 따라 HTML 블록이 끝나는 조건이 다르다. */
    int last_line_has_list_loosening_effect;
    int consecutive_blank_lines;
    int last_n_implicit_parents_beg;
    int last_n_implicit_parents_end;
};

/* 줄의 유형은 아직 확정된 블록과 다르다. 예를 들어 일반 텍스트도 다음 줄의 밑줄에 따라
 * 제목이 될 수 있다. */
enum MD_LINETYPE_tag {
    MD_LINE_BLANK,
    MD_LINE_HR,
    MD_LINE_ATXHEADER,
    MD_LINE_SETEXTHEADER,
    MD_LINE_SETEXTUNDERLINE,
    MD_LINE_INDENTEDCODE,
    MD_LINE_FENCEDCODE,
    MD_LINE_HTML,
    MD_LINE_TEXT,
    MD_LINE_TABLE,
    MD_LINE_TABLEUNDERLINE
};
typedef enum MD_LINETYPE_tag MD_LINETYPE;

/* 한 줄을 분석한 결과다. [beg, end)는 컨테이너 기호 등을 제외하고 다음 단계에서 읽을
 * 구간이다. */
typedef struct MD_LINE_ANALYSIS_tag MD_LINE_ANALYSIS;
struct MD_LINE_ANALYSIS_tag {
    MD_LINETYPE type;
    unsigned data;
    int enforce_new_block;
    OFF beg;
    OFF end;
    unsigned indent;        /* 들여쓰기 칸 수 */
};

struct MD_LINE_tag {
    OFF beg;
    OFF end;
};

typedef struct MD_VERBATIMLINE_tag MD_VERBATIMLINE;
struct MD_VERBATIMLINE_tag {
    OFF beg;
    OFF end;
    OFF indent;
};


/*****************************************
 *** 문자 판별과 콜백 호출을 돕는 함수 ***
 *****************************************/

/* 입력 시작점을 기준으로 위치를 문자 또는 포인터로 바꾼다. */
#define CH(off)                 (ctx->text[(off)])
#define STR(off)                (ctx->text + (off))

/* 128 미만의 코드 포인트는 ASCII와 같은 값을 갖는다고 가정한다. */
#define ISIN_(ch, ch_min, ch_max)       ((ch_min) <= (unsigned)(ch) && (unsigned)(ch) <= (ch_max))
#define ISANYOF_(ch, palette)           ((ch) != _T('\0')  &&  md_strchr((palette), (ch)) != NULL)
#define ISANYOF2_(ch, ch1, ch2)         ((ch) == (ch1) || (ch) == (ch2))
#define ISANYOF3_(ch, ch1, ch2, ch3)    ((ch) == (ch1) || (ch) == (ch2) || (ch) == (ch3))
#define ISASCII_(ch)                    ((unsigned)(ch) <= 127)
#define ISBLANK_(ch)                    (ISANYOF2_((ch), _T(' '), _T('\t')))
#define ISNEWLINE_(ch)                  (ISANYOF2_((ch), _T('\r'), _T('\n')))
#define ISWHITESPACE_(ch)               (ISBLANK_(ch) || ISANYOF2_((ch), _T('\v'), _T('\f')))
#define ISCNTRL_(ch)                    ((unsigned)(ch) <= 31 || (unsigned)(ch) == 127)
#define ISCNTRLORWHITESPACE_(ch)        ((unsigned)(ch) <= 32 || (unsigned)(ch) == 127)
#define ISPUNCT_(ch)                    (ISIN_(ch, 33, 47) || ISIN_(ch, 58, 64) || ISIN_(ch, 91, 96) || ISIN_(ch, 123, 126))
#define ISUPPER_(ch)                    (ISIN_(ch, _T('A'), _T('Z')))
#define ISLOWER_(ch)                    (ISIN_(ch, _T('a'), _T('z')))
#define ISALPHA_(ch)                    (ISUPPER_(ch) || ISLOWER_(ch))
#define ISDIGIT_(ch)                    (ISIN_(ch, _T('0'), _T('9')))
#define ISXDIGIT_(ch)                   (ISDIGIT_(ch) || ISIN_(ch, _T('A'), _T('F')) || ISIN_(ch, _T('a'), _T('f')))
#define ISALNUM_(ch)                    (ISALPHA_(ch) || ISDIGIT_(ch))

#define ISANYOF(off, palette)           ISANYOF_(CH(off), (palette))
#define ISANYOF2(off, ch1, ch2)         ISANYOF2_(CH(off), (ch1), (ch2))
#define ISANYOF3(off, ch1, ch2, ch3)    ISANYOF3_(CH(off), (ch1), (ch2), (ch3))
#define ISASCII(off)                    ISASCII_(CH(off))
#define ISBLANK(off)                    ISBLANK_(CH(off))
#define ISNEWLINE(off)                  ISNEWLINE_(CH(off))
#define ISWHITESPACE(off)               ISWHITESPACE_(CH(off))
#define ISCNTRL(off)                    ISCNTRL_(CH(off))
#define ISCNTRLORWHITESPACE(off)        ISCNTRLORWHITESPACE_(CH(off))
#define ISPUNCT(off)                    ISPUNCT_(CH(off))
#define ISUPPER(off)                    ISUPPER_(CH(off))
#define ISLOWER(off)                    ISLOWER_(CH(off))
#define ISALPHA(off)                    ISALPHA_(CH(off))
#define ISDIGIT(off)                    ISDIGIT_(CH(off))
#define ISXDIGIT(off)                   ISXDIGIT_(CH(off))
#define ISALNUM(off)                    ISALNUM_(CH(off))


#if defined MD4C_USE_UTF16
    #include <wchar.h>  /* 와이드 문자 검색 함수 wmemchr() 등 */

    #define md_memchr wmemchr
    #define md_strchr wcschr
    #define md_strlen wcslen
#else
    #define md_memchr memchr
    #define md_strchr strchr
    #define md_strlen strlen
#endif


/* ASCII 문자 n개를 대소문자 구분 없이 비교한다. */
static inline int
md_ascii_case_eq(const CHAR* s1, const CHAR* s2, SZ n)
{
    OFF i;
    for(i = 0; i < n; i++) {
        CHAR ch1 = s1[i];
        CHAR ch2 = s2[i];

        if(ISLOWER_(ch1))
            ch1 += ('A'-'a');
        if(ISLOWER_(ch2))
            ch2 += ('A'-'a');
        if(ch1 != ch2)
            return false;
    }
    return true;
}

/* ASCII 문자열의 앞 n개 문자가 그대로 일치하는지 검사한다. */
static inline int
md_ascii_eq(const CHAR* s1, const CHAR* s2, SZ n)
{
    return memcmp(s1, s2, n * sizeof(CHAR)) == 0;
}

/* NUL이 있는 지점에서 텍스트를 나눠 MD_TEXT_NULLCHAR 콜백으로 따로 전달한다. */
static int
md_text_with_null_replacement(MD_CTX* ctx, MD_TEXTTYPE type, const CHAR* str, SZ size)
{
    OFF off = 0;
    int ret = 0;

    while(1) {
        while(off < size  &&  str[off] != _T('\0'))
            off++;

        if(off > 0) {
            ret = ctx->parser.text(type, str, off, ctx->userdata);
            if(ret != 0)
                return ret;

            str += off;
            size -= off;
            off = 0;
        }

        if(off >= size)
            return 0;

        ret = ctx->parser.text(MD_TEXT_NULLCHAR, _T(""), 1, ctx->userdata);
        if(ret != 0)
            return ret;
        off++;
    }
}


/* 실패하면 반환값을 유지한 채 호출한 함수의 공통 정리 경로로 이동한다. */
#define MD_CHECK(func)                                                      \
    do {                                                                    \
        ret = (func);                                                       \
        if(ret != 0)                                                        \
            goto abort;                                                     \
    } while(0)


/* 임시 버퍼가 부족한 경우에만 늘리고 기존 용량이 충분하면 그대로 쓴다. */
#define MD_TEMP_BUFFER(sz)                                                  \
    do {                                                                    \
        if((sz) > ctx->alloc_buffer) {                                      \
            CHAR* new_buffer;                                               \
            SZ new_size = ((sz) + (sz) / 2 + 128) & ~127;                   \
                                                                            \
            new_buffer = realloc(ctx->buffer, new_size);                    \
            if(new_buffer == NULL) {                                        \
                MD_LOG("realloc() failed.");                                \
                ret = -1;                                                   \
                goto abort;                                                 \
            }                                                               \
                                                                            \
            ctx->buffer = new_buffer;                                       \
            ctx->alloc_buffer = new_size;                                   \
        }                                                                   \
    } while(0)


/* 블록과 인라인 요소에 들어갈 때와 나올 때 사용자 콜백을 호출한다. 콜백이 0 이외의 값을
 * 돌려주면 파싱도 그 값으로 중단한다. */
#define MD_ENTER_BLOCK(type, arg)                                           \
    do {                                                                    \
        ret = ctx->parser.enter_block((type), (arg), ctx->userdata);        \
        if(ret != 0) {                                                      \
            MD_LOG("Aborted from enter_block() callback.");                 \
            goto abort;                                                     \
        }                                                                   \
    } while(0)

#define MD_LEAVE_BLOCK(type, arg)                                           \
    do {                                                                    \
        ret = ctx->parser.leave_block((type), (arg), ctx->userdata);        \
        if(ret != 0) {                                                      \
            MD_LOG("Aborted from leave_block() callback.");                 \
            goto abort;                                                     \
        }                                                                   \
    } while(0)

#define MD_ENTER_SPAN(type, arg)                                            \
    do {                                                                    \
        ret = ctx->parser.enter_span((type), (arg), ctx->userdata);         \
        if(ret != 0) {                                                      \
            MD_LOG("Aborted from enter_span() callback.");                  \
            goto abort;                                                     \
        }                                                                   \
    } while(0)

#define MD_LEAVE_SPAN(type, arg)                                            \
    do {                                                                    \
        ret = ctx->parser.leave_span((type), (arg), ctx->userdata);         \
        if(ret != 0) {                                                      \
            MD_LOG("Aborted from leave_span() callback.");                  \
            goto abort;                                                     \
        }                                                                   \
    } while(0)

#define MD_TEXT(type, str, size)                                            \
    do {                                                                    \
        if((size) > 0) {                                                    \
            ret = ctx->parser.text((type), (str), (size), ctx->userdata);   \
            if(ret != 0) {                                                  \
                MD_LOG("Aborted from text() callback.");                    \
                goto abort;                                                 \
            }                                                               \
        }                                                                   \
    } while(0)

#define MD_TEXT_INSECURE(type, str, size)                                   \
    do {                                                                    \
        if((size) > 0) {                                                    \
            ret = md_text_with_null_replacement(ctx, type, str, size);      \
            if(ret != 0) {                                                  \
                MD_LOG("Aborted from text() callback.");                    \
                goto abort;                                                 \
            }                                                               \
        }                                                                   \
    } while(0)


/* 입력 위치가 어느 줄에 속하는지 찾는다. 줄 사이의 공백에 걸리면 다음 줄을 선택한다. */
static const MD_LINE*
md_lookup_line(OFF off, const MD_LINE* lines, MD_SIZE n_lines, MD_SIZE* p_line_index)
{
    MD_SIZE lo, hi;
    MD_SIZE pivot;
    const MD_LINE* line;

    lo = 0;
    hi = n_lines - 1;
    while(lo <= hi) {
        pivot = (lo + hi) / 2;
        line = &lines[pivot];

        if(off < line->beg) {
            if(hi == 0  ||  lines[hi-1].end < off) {
                if(p_line_index != NULL)
                    *p_line_index = pivot;
                return line;
            }
            hi = pivot - 1;
        } else if(off > line->end) {
            lo = pivot + 1;
        } else {
            if(p_line_index != NULL)
                *p_line_index = pivot;
            return line;
        }
    }

    return NULL;
}


/********************************************
 *** 유니코드 문자 분류와 대소문자 정규화 ***
 ********************************************/

typedef struct MD_UNICODE_FOLD_INFO_tag MD_UNICODE_FOLD_INFO;
struct MD_UNICODE_FOLD_INFO_tag {
    unsigned codepoints[3];
    unsigned n_codepoints;
};


#if defined MD4C_USE_UTF16 || defined MD4C_USE_UTF8
    /* 정렬된 코드 포인트 표를 이진 탐색한다. 연속 구간은 시작값에 0x40000000, 끝값에
     * 0x80000000을 붙여 두 칸에 담는다. 찾으면 첫 칸의 인덱스를, 없으면 -1을 반환한다. */
    static int
    md_unicode_bsearch__(unsigned codepoint, const unsigned* map, size_t map_size)
    {
        int beg, end;
        int pivot_beg, pivot_end;

        beg = 0;
        end = (int) map_size-1;
        while(beg <= end) {
            /* 중간 위치가 구간의 한쪽 끝이면 다른 쪽 끝까지 포함해 비교한다. */
            pivot_beg = pivot_end = (beg + end) / 2;
            if(map[pivot_end] & 0x40000000)
                pivot_end++;
            if(map[pivot_beg] & 0x80000000)
                pivot_beg--;

            if(codepoint < (map[pivot_beg] & 0x00ffffff))
                end = pivot_beg - 1;
            else if(codepoint > (map[pivot_end] & 0x00ffffff))
                beg = pivot_end + 1;
            else
                return pivot_beg;
        }

        return -1;
    }

    static int
    md_is_unicode_whitespace__(unsigned codepoint)
    {
#define R(cp_min, cp_max)   ((cp_min) | 0x40000000), ((cp_max) | 0x80000000)
#define S(cp)               (cp)
        /* scripts/build_whitespace_map.py로 만든 유니코드 공백 구분자(Zs) 표 */
        static const unsigned WHITESPACE_MAP[] = {
            S(0x0020), S(0x00a0), S(0x1680), R(0x2000,0x200a), S(0x202f), S(0x205f), S(0x3000)
        };
#undef R
#undef S

        /* 흔한 ASCII 공백은 먼저 판별한다. CommonMark가 추가로 공백으로 보는 제어 문자도
         * 여기에 포함된다. */
        if(codepoint <= 0x7f)
            return ISWHITESPACE_(codepoint);

        return (md_unicode_bsearch__(codepoint, WHITESPACE_MAP, SIZEOF_ARRAY(WHITESPACE_MAP)) >= 0);
    }

    static int
    md_is_unicode_punct__(unsigned codepoint)
    {
#define R(cp_min, cp_max)   ((cp_min) | 0x40000000), ((cp_max) | 0x80000000)
#define S(cp)               (cp)
        /* scripts/build_punct_map.py로 만든 유니코드 문장 부호(P)와 기호(S) 표 */
        static const unsigned PUNCT_MAP[] = {
            R(0x0021,0x002f), R(0x003a,0x0040), R(0x005b,0x0060), R(0x007b,0x007e), R(0x00a1,0x00a9),
            R(0x00ab,0x00ac), R(0x00ae,0x00b1), S(0x00b4), R(0x00b6,0x00b8), S(0x00bb), S(0x00bf), S(0x00d7),
            S(0x00f7), R(0x02c2,0x02c5), R(0x02d2,0x02df), R(0x02e5,0x02eb), S(0x02ed), R(0x02ef,0x02ff), S(0x0375),
            S(0x037e), R(0x0384,0x0385), S(0x0387), S(0x03f6), S(0x0482), R(0x055a,0x055f), R(0x0589,0x058a),
            R(0x058d,0x058f), S(0x05be), S(0x05c0), S(0x05c3), S(0x05c6), R(0x05f3,0x05f4), R(0x0606,0x060f),
            S(0x061b), R(0x061d,0x061f), R(0x066a,0x066d), S(0x06d4), S(0x06de), S(0x06e9), R(0x06fd,0x06fe),
            R(0x0700,0x070d), R(0x07f6,0x07f9), R(0x07fe,0x07ff), R(0x0830,0x083e), S(0x085e), S(0x0888),
            R(0x0964,0x0965), S(0x0970), R(0x09f2,0x09f3), R(0x09fa,0x09fb), S(0x09fd), S(0x0a76), R(0x0af0,0x0af1),
            S(0x0b70), R(0x0bf3,0x0bfa), S(0x0c77), S(0x0c7f), S(0x0c84), S(0x0d4f), S(0x0d79), S(0x0df4), S(0x0e3f),
            S(0x0e4f), R(0x0e5a,0x0e5b), R(0x0f01,0x0f17), R(0x0f1a,0x0f1f), S(0x0f34), S(0x0f36), S(0x0f38),
            R(0x0f3a,0x0f3d), S(0x0f85), R(0x0fbe,0x0fc5), R(0x0fc7,0x0fcc), R(0x0fce,0x0fda), R(0x104a,0x104f),
            R(0x109e,0x109f), S(0x10fb), R(0x1360,0x1368), R(0x1390,0x1399), S(0x1400), R(0x166d,0x166e),
            R(0x169b,0x169c), R(0x16eb,0x16ed), R(0x1735,0x1736), R(0x17d4,0x17d6), R(0x17d8,0x17db),
            R(0x1800,0x180a), S(0x1940), R(0x1944,0x1945), R(0x19de,0x19ff), R(0x1a1e,0x1a1f), R(0x1aa0,0x1aa6),
            R(0x1aa8,0x1aad), R(0x1b4e,0x1b4f), R(0x1b5a,0x1b6a), R(0x1b74,0x1b7f), R(0x1bfc,0x1bff),
            R(0x1c3b,0x1c3f), R(0x1c7e,0x1c7f), R(0x1cc0,0x1cc7), S(0x1cd3), S(0x1fbd), R(0x1fbf,0x1fc1),
            R(0x1fcd,0x1fcf), R(0x1fdd,0x1fdf), R(0x1fed,0x1fef), R(0x1ffd,0x1ffe), R(0x2010,0x2027),
            R(0x2030,0x205e), R(0x207a,0x207e), R(0x208a,0x208e), R(0x20a0,0x20c4), R(0x2100,0x2101),
            R(0x2103,0x2106), R(0x2108,0x2109), S(0x2114), R(0x2116,0x2118), R(0x211e,0x2123), S(0x2125), S(0x2127),
            S(0x2129), S(0x212e), R(0x213a,0x213b), R(0x2140,0x2144), R(0x214a,0x214d), S(0x214f), R(0x218a,0x218b),
            R(0x2190,0x2429), R(0x2440,0x244a), R(0x249c,0x24e9), R(0x2500,0x2775), R(0x2794,0x2b73),
            R(0x2b76,0x2bff), R(0x2ce5,0x2cea), R(0x2cf9,0x2cfc), R(0x2cfe,0x2cff), S(0x2d70), R(0x2e00,0x2e2e),
            R(0x2e30,0x2e5d), R(0x2e60,0x2e63), R(0x2e80,0x2e99), R(0x2e9b,0x2ef3), R(0x2f00,0x2fd5),
            R(0x2ff0,0x2fff), R(0x3001,0x3004), R(0x3008,0x3020), S(0x3030), R(0x3036,0x3037), R(0x303d,0x303f),
            R(0x309b,0x309c), S(0x30a0), S(0x30fb), R(0x3190,0x3191), R(0x3196,0x319f), R(0x31c0,0x31e5), S(0x31ef),
            R(0x3200,0x321e), R(0x322a,0x3247), S(0x3250), R(0x3260,0x327f), R(0x328a,0x32b0), R(0x32c0,0x33ff),
            R(0x4dc0,0x4dff), R(0xa490,0xa4c6), R(0xa4fe,0xa4ff), R(0xa60d,0xa60f), S(0xa673), S(0xa67e),
            R(0xa6f2,0xa6f7), R(0xa700,0xa716), R(0xa720,0xa721), R(0xa789,0xa78a), R(0xa828,0xa82b),
            R(0xa836,0xa839), R(0xa874,0xa877), R(0xa8ce,0xa8cf), R(0xa8f8,0xa8fa), S(0xa8fc), R(0xa92e,0xa92f),
            S(0xa95f), R(0xa9c1,0xa9cd), R(0xa9de,0xa9df), R(0xaa5c,0xaa5f), R(0xaa77,0xaa79), R(0xaade,0xaadf),
            R(0xaaf0,0xaaf1), S(0xab5b), R(0xab6a,0xab6b), S(0xabeb), S(0xfb29), R(0xfbb2,0xfbd2), R(0xfd3e,0xfd4f),
            R(0xfd90,0xfd91), R(0xfdc8,0xfdcf), R(0xfdfc,0xfdff), R(0xfe10,0xfe19), R(0xfe30,0xfe52),
            R(0xfe54,0xfe66), R(0xfe68,0xfe6b), R(0xff01,0xff0f), R(0xff1a,0xff20), R(0xff3b,0xff40),
            R(0xff5b,0xff65), R(0xffe0,0xffe6), R(0xffe8,0xffee), R(0xfffc,0xfffd), R(0x10100,0x10102),
            R(0x10137,0x1013f), R(0x10179,0x10189), R(0x1018c,0x1018e), R(0x10190,0x1019c), S(0x101a0),
            R(0x101d0,0x101fc), S(0x1039f), S(0x103d0), S(0x1056f), S(0x10857), R(0x10877,0x10878), S(0x1091f),
            S(0x1093f), R(0x10a50,0x10a58), S(0x10a7f), S(0x10ac8), R(0x10af0,0x10af6), R(0x10b39,0x10b3f),
            R(0x10b99,0x10b9c), S(0x10d6e), R(0x10d8e,0x10d8f), S(0x10ead), R(0x10ec9,0x10eca), R(0x10ed0,0x10ed8),
            R(0x10f55,0x10f59), R(0x10f86,0x10f89), R(0x11047,0x1104d), R(0x110bb,0x110bc), R(0x110be,0x110c1),
            R(0x11140,0x11143), R(0x11174,0x11175), R(0x111c5,0x111c8), S(0x111cd), S(0x111db), R(0x111dd,0x111df),
            R(0x11238,0x1123d), S(0x112a9), R(0x113d4,0x113d5), R(0x113d7,0x113d8), R(0x1144b,0x1144f),
            R(0x1145a,0x1145b), S(0x1145d), S(0x114c6), R(0x115c1,0x115d7), R(0x11641,0x11643), R(0x11660,0x1166c),
            S(0x116b9), R(0x1173c,0x1173f), S(0x1183b), R(0x11944,0x11946), S(0x119e2), R(0x11a3f,0x11a46),
            R(0x11a9a,0x11a9c), R(0x11a9e,0x11aa2), R(0x11b00,0x11b09), S(0x11be1), R(0x11c41,0x11c45),
            R(0x11c70,0x11c71), R(0x11ef7,0x11ef8), R(0x11f43,0x11f4f), R(0x11fd5,0x11ff1), S(0x11fff),
            R(0x12470,0x12474), R(0x12ff1,0x12ff2), R(0x16a6e,0x16a6f), S(0x16af5), R(0x16b37,0x16b3f),
            R(0x16b44,0x16b45), R(0x16d6d,0x16d6f), R(0x16e97,0x16e9a), S(0x16fe2), S(0x1bc9c), S(0x1bc9f),
            R(0x1cc00,0x1ccef), R(0x1ccfa,0x1ccfc), R(0x1cd00,0x1ceb3), R(0x1ceba,0x1ced0), R(0x1ced2,0x1ced4),
            R(0x1cedd,0x1cefd), R(0x1cf50,0x1cfc3), R(0x1d000,0x1d0f5), R(0x1d100,0x1d126), R(0x1d129,0x1d164),
            R(0x1d16a,0x1d16c), R(0x1d183,0x1d184), R(0x1d18c,0x1d1a9), R(0x1d1ae,0x1d241), S(0x1d245),
            R(0x1d253,0x1d25a), R(0x1d25d,0x1d25e), R(0x1d260,0x1d27f), R(0x1d300,0x1d356), S(0x1d6c1), S(0x1d6db),
            S(0x1d6fb), S(0x1d715), S(0x1d735), S(0x1d74f), S(0x1d76f), S(0x1d789), S(0x1d7a9), S(0x1d7c3),
            R(0x1d800,0x1d9ff), R(0x1da37,0x1da3a), R(0x1da6d,0x1da74), R(0x1da76,0x1da83), R(0x1da85,0x1da8b),
            R(0x1db00,0x1db1c), S(0x1e14f), S(0x1e2ff), S(0x1e5ff), R(0x1e95e,0x1e95f), S(0x1ecac), S(0x1ecb0),
            S(0x1ed2e), R(0x1eef0,0x1eef1), R(0x1f000,0x1f02b), R(0x1f030,0x1f093), R(0x1f0a0,0x1f0ae),
            R(0x1f0b1,0x1f0bf), R(0x1f0c1,0x1f0cf), R(0x1f0d1,0x1f0f5), R(0x1f10d,0x1f1ae), R(0x1f1e6,0x1f202),
            R(0x1f210,0x1f23b), R(0x1f240,0x1f248), R(0x1f250,0x1f251), R(0x1f260,0x1f265), R(0x1f300,0x1f6d9),
            R(0x1f6dc,0x1f6ec), R(0x1f6f0,0x1f6fc), R(0x1f700,0x1f7db), R(0x1f7e0,0x1f7eb), R(0x1f7f0,0x1f80b),
            R(0x1f810,0x1f847), R(0x1f850,0x1f859), R(0x1f860,0x1f887), R(0x1f890,0x1f8ad), R(0x1f8b0,0x1f8bb),
            R(0x1f8c0,0x1f8c1), R(0x1f8d0,0x1f8d8), R(0x1f900,0x1fa57), R(0x1fa60,0x1fa6d), R(0x1fa70,0x1fa7c),
            R(0x1fa80,0x1fac6), S(0x1fac8), R(0x1facc,0x1fadd), R(0x1fadf,0x1faeb), R(0x1faef,0x1fafa),
            R(0x1fb00,0x1fb92), R(0x1fb94,0x1fbef), S(0x1fbfa)
        };
#undef R
#undef S

        /* 자주 나오는 ASCII 문장 부호는 표를 검색하지 않고 판별한다. */
        if(codepoint <= 0x7f)
            return ISPUNCT_(codepoint);

        return (md_unicode_bsearch__(codepoint, PUNCT_MAP, SIZEOF_ARRAY(PUNCT_MAP)) >= 0);
    }

    /* 대소문자를 무시한 비교에 쓸 코드 포인트 열을 구한다. 한 글자를 바꾸면 최대 세
     * 글자가 되므로 결과 길이도 함께 기록한다. */
    static void
    md_get_unicode_fold_info(unsigned codepoint, MD_UNICODE_FOLD_INFO* info)
    {
#define R(cp_min, cp_max)   ((cp_min) | 0x40000000), ((cp_max) | 0x80000000)
#define S(cp)               (cp)
        /* scripts/build_folding_map.py로 만든 변환표다. 변환 결과의 길이에 따라 1, 2,
         * 3으로 나누었다. */
        static const unsigned FOLD_MAP_1[] = {
            R(0x0041,0x005a), S(0x00b5), R(0x00c0,0x00d6), R(0x00d8,0x00de), R(0x0100,0x012e), R(0x0132,0x0136),
            R(0x0139,0x0147), R(0x014a,0x0176), S(0x0178), R(0x0179,0x017d), S(0x017f), S(0x0181), S(0x0182),
            S(0x0184), S(0x0186), S(0x0187), S(0x0189), S(0x018a), S(0x018b), S(0x018e), S(0x018f), S(0x0190),
            S(0x0191), S(0x0193), S(0x0194), S(0x0196), S(0x0197), S(0x0198), S(0x019c), S(0x019d), S(0x019f),
            R(0x01a0,0x01a4), S(0x01a6), S(0x01a7), S(0x01a9), S(0x01ac), S(0x01ae), S(0x01af), S(0x01b1), S(0x01b2),
            S(0x01b3), S(0x01b5), S(0x01b7), S(0x01b8), S(0x01bc), S(0x01c4), S(0x01c5), S(0x01c7), S(0x01c8),
            S(0x01ca), R(0x01cb,0x01db), R(0x01de,0x01ee), S(0x01f1), S(0x01f2), S(0x01f4), S(0x01f6), S(0x01f7),
            R(0x01f8,0x021e), S(0x0220), R(0x0222,0x0232), S(0x023a), S(0x023b), S(0x023d), S(0x023e), S(0x0241),
            S(0x0243), S(0x0244), S(0x0245), R(0x0246,0x024e), S(0x0345), S(0x0370), S(0x0372), S(0x0376), S(0x037f),
            S(0x0386), R(0x0388,0x038a), S(0x038c), S(0x038e), S(0x038f), R(0x0391,0x03a1), R(0x03a3,0x03ab),
            S(0x03c2), S(0x03cf), S(0x03d0), S(0x03d1), S(0x03d5), S(0x03d6), R(0x03d8,0x03ee), S(0x03f0), S(0x03f1),
            S(0x03f4), S(0x03f5), S(0x03f7), S(0x03f9), S(0x03fa), R(0x03fd,0x03ff), R(0x0400,0x040f),
            R(0x0410,0x042f), R(0x0460,0x0480), R(0x048a,0x04be), S(0x04c0), R(0x04c1,0x04cd), R(0x04d0,0x052e),
            R(0x0531,0x0556), R(0x10a0,0x10c5), S(0x10c7), S(0x10cd), R(0x13f8,0x13fd), S(0x1c80), S(0x1c81),
            S(0x1c82), S(0x1c83), S(0x1c84), S(0x1c85), S(0x1c86), S(0x1c87), S(0x1c88), S(0x1c89), R(0x1c90,0x1cba),
            R(0x1cbd,0x1cbf), R(0x1e00,0x1e94), S(0x1e9b), R(0x1ea0,0x1efe), R(0x1f08,0x1f0f), R(0x1f18,0x1f1d),
            R(0x1f28,0x1f2f), R(0x1f38,0x1f3f), R(0x1f48,0x1f4d), S(0x1f59), S(0x1f5b), S(0x1f5d), S(0x1f5f),
            R(0x1f68,0x1f6f), S(0x1fb8), S(0x1fb9), S(0x1fba), S(0x1fbb), S(0x1fbe), R(0x1fc8,0x1fcb), S(0x1fd8),
            S(0x1fd9), S(0x1fda), S(0x1fdb), S(0x1fe8), S(0x1fe9), S(0x1fea), S(0x1feb), S(0x1fec), S(0x1ff8),
            S(0x1ff9), S(0x1ffa), S(0x1ffb), S(0x2126), S(0x212a), S(0x212b), S(0x2132), R(0x2160,0x216f), S(0x2183),
            R(0x24b6,0x24cf), R(0x2c00,0x2c2f), S(0x2c60), S(0x2c62), S(0x2c63), S(0x2c64), R(0x2c67,0x2c6b),
            S(0x2c6d), S(0x2c6e), S(0x2c6f), S(0x2c70), S(0x2c72), S(0x2c75), S(0x2c7e), S(0x2c7f), R(0x2c80,0x2ce2),
            S(0x2ceb), S(0x2ced), S(0x2cf2), R(0xa640,0xa66c), R(0xa680,0xa69a), R(0xa722,0xa72e), R(0xa732,0xa76e),
            S(0xa779), S(0xa77b), S(0xa77d), R(0xa77e,0xa786), S(0xa78b), S(0xa78d), S(0xa790), S(0xa792),
            R(0xa796,0xa7a8), S(0xa7aa), S(0xa7ab), S(0xa7ac), S(0xa7ad), S(0xa7ae), S(0xa7b0), S(0xa7b1), S(0xa7b2),
            S(0xa7b3), R(0xa7b4,0xa7c2), S(0xa7c4), S(0xa7c5), S(0xa7c6), S(0xa7c7), S(0xa7c9), S(0xa7cb),
            R(0xa7cc,0xa7da), S(0xa7dc), S(0xa7dd), S(0xa7e2), S(0xa7f5), S(0xab6c), S(0xab6d), R(0xab70,0xabbf),
            R(0xff21,0xff3a), R(0x10400,0x10427), R(0x104b0,0x104d3), R(0x10570,0x1057a), R(0x1057c,0x1058a),
            R(0x1058c,0x10592), S(0x10594), S(0x10595), R(0x10c80,0x10cb2), R(0x10d50,0x10d65), R(0x118a0,0x118bf),
            R(0x16e40,0x16e5f), R(0x16ea0,0x16eb8), S(0x1df40), S(0x1df48), S(0x1df4a), S(0x1df4d), S(0x1df51),
            R(0x1df68,0x1df6e), R(0x1df72,0x1df7e), R(0x1e900,0x1e921)
        };
        static const unsigned FOLD_MAP_1_DATA[] = {
            0x0061, 0x007a, 0x03bc, 0x00e0, 0x00f6, 0x00f8, 0x00fe, 0x0101, 0x012f, 0x0133, 0x0137, 0x013a, 0x0148,
            0x014b, 0x0177, 0x00ff, 0x017a, 0x017e, 0x0073, 0x0253, 0x0183, 0x0185, 0x0254, 0x0188, 0x0256, 0x0257,
            0x018c, 0x01dd, 0x0259, 0x025b, 0x0192, 0x0260, 0x0263, 0x0269, 0x0268, 0x0199, 0x026f, 0x0272, 0x0275,
            0x01a1, 0x01a5, 0x0280, 0x01a8, 0x0283, 0x01ad, 0x0288, 0x01b0, 0x028a, 0x028b, 0x01b4, 0x01b6, 0x0292,
            0x01b9, 0x01bd, 0x01c6, 0x01c6, 0x01c9, 0x01c9, 0x01cc, 0x01cc, 0x01dc, 0x01df, 0x01ef, 0x01f3, 0x01f3,
            0x01f5, 0x0195, 0x01bf, 0x01f9, 0x021f, 0x019e, 0x0223, 0x0233, 0x2c65, 0x023c, 0x019a, 0x2c66, 0x0242,
            0x0180, 0x0289, 0x028c, 0x0247, 0x024f, 0x03b9, 0x0371, 0x0373, 0x0377, 0x03f3, 0x03ac, 0x03ad, 0x03af,
            0x03cc, 0x03cd, 0x03ce, 0x03b1, 0x03c1, 0x03c3, 0x03cb, 0x03c3, 0x03d7, 0x03b2, 0x03b8, 0x03c6, 0x03c0,
            0x03d9, 0x03ef, 0x03ba, 0x03c1, 0x03b8, 0x03b5, 0x03f8, 0x03f2, 0x03fb, 0x037b, 0x037d, 0x0450, 0x045f,
            0x0430, 0x044f, 0x0461, 0x0481, 0x048b, 0x04bf, 0x04cf, 0x04c2, 0x04ce, 0x04d1, 0x052f, 0x0561, 0x0586,
            0x2d00, 0x2d25, 0x2d27, 0x2d2d, 0x13f0, 0x13f5, 0x0432, 0x0434, 0x043e, 0x0441, 0x0442, 0x0442, 0x044a,
            0x0463, 0xa64b, 0x1c8a, 0x10d0, 0x10fa, 0x10fd, 0x10ff, 0x1e01, 0x1e95, 0x1e61, 0x1ea1, 0x1eff, 0x1f00,
            0x1f07, 0x1f10, 0x1f15, 0x1f20, 0x1f27, 0x1f30, 0x1f37, 0x1f40, 0x1f45, 0x1f51, 0x1f53, 0x1f55, 0x1f57,
            0x1f60, 0x1f67, 0x1fb0, 0x1fb1, 0x1f70, 0x1f71, 0x03b9, 0x1f72, 0x1f75, 0x1fd0, 0x1fd1, 0x1f76, 0x1f77,
            0x1fe0, 0x1fe1, 0x1f7a, 0x1f7b, 0x1fe5, 0x1f78, 0x1f79, 0x1f7c, 0x1f7d, 0x03c9, 0x006b, 0x00e5, 0x214e,
            0x2170, 0x217f, 0x2184, 0x24d0, 0x24e9, 0x2c30, 0x2c5f, 0x2c61, 0x026b, 0x1d7d, 0x027d, 0x2c68, 0x2c6c,
            0x0251, 0x0271, 0x0250, 0x0252, 0x2c73, 0x2c76, 0x023f, 0x0240, 0x2c81, 0x2ce3, 0x2cec, 0x2cee, 0x2cf3,
            0xa641, 0xa66d, 0xa681, 0xa69b, 0xa723, 0xa72f, 0xa733, 0xa76f, 0xa77a, 0xa77c, 0x1d79, 0xa77f, 0xa787,
            0xa78c, 0x0265, 0xa791, 0xa793, 0xa797, 0xa7a9, 0x0266, 0x025c, 0x0261, 0x026c, 0x026a, 0x029e, 0x0287,
            0x029d, 0xab53, 0xa7b5, 0xa7c3, 0xa794, 0x0282, 0x1d8e, 0xa7c8, 0xa7ca, 0x0264, 0xa7cd, 0xa7db, 0x019b,
            0x0277, 0x027c, 0xa7f6, 0xab4b, 0xab4c, 0x13a0, 0x13ef, 0xff41, 0xff5a, 0x10428, 0x1044f, 0x104d8,
            0x104fb, 0x10597, 0x105a1, 0x105a3, 0x105b1, 0x105b3, 0x105b9, 0x105bb, 0x105bc, 0x10cc0, 0x10cf2,
            0x10d70, 0x10d85, 0x118c0, 0x118df, 0x16e60, 0x16e7f, 0x16ebb, 0x16ed3, 0x1df41, 0x1df49, 0x1df4b,
            0x1df4e, 0x1df52, 0x1df69, 0x1df6f, 0x1df73, 0x1df7f, 0x1e922, 0x1e943
        };
        static const unsigned FOLD_MAP_2[] = {
            S(0x00df), S(0x0130), S(0x0149), S(0x01f0), S(0x0587), S(0x1e96), S(0x1e97), S(0x1e98), S(0x1e99),
            S(0x1e9a), S(0x1e9e), S(0x1f50), R(0x1f80,0x1f87), R(0x1f88,0x1f8f), R(0x1f90,0x1f97), R(0x1f98,0x1f9f),
            R(0x1fa0,0x1fa7), R(0x1fa8,0x1faf), S(0x1fb2), S(0x1fb3), S(0x1fb4), S(0x1fb6), S(0x1fbc), S(0x1fc2),
            S(0x1fc3), S(0x1fc4), S(0x1fc6), S(0x1fcc), S(0x1fd6), S(0x1fe4), S(0x1fe6), S(0x1ff2), S(0x1ff3),
            S(0x1ff4), S(0x1ff6), S(0x1ffc), S(0xfb00), S(0xfb01), S(0xfb02), S(0xfb05), S(0xfb06), S(0xfb13),
            S(0xfb14), S(0xfb15), S(0xfb16), S(0xfb17), S(0x1df95)
        };
        static const unsigned FOLD_MAP_2_DATA[] = {
            0x0073,0x0073, 0x0069,0x0307, 0x02bc,0x006e, 0x006a,0x030c, 0x0565,0x0582, 0x0068,0x0331, 0x0074,0x0308,
            0x0077,0x030a, 0x0079,0x030a, 0x0061,0x02be, 0x0073,0x0073, 0x03c5,0x0313, 0x1f00,0x03b9, 0x1f07,0x03b9,
            0x1f00,0x03b9, 0x1f07,0x03b9, 0x1f20,0x03b9, 0x1f27,0x03b9, 0x1f20,0x03b9, 0x1f27,0x03b9, 0x1f60,0x03b9,
            0x1f67,0x03b9, 0x1f60,0x03b9, 0x1f67,0x03b9, 0x1f70,0x03b9, 0x03b1,0x03b9, 0x03ac,0x03b9, 0x03b1,0x0342,
            0x03b1,0x03b9, 0x1f74,0x03b9, 0x03b7,0x03b9, 0x03ae,0x03b9, 0x03b7,0x0342, 0x03b7,0x03b9, 0x03b9,0x0342,
            0x03c1,0x0313, 0x03c5,0x0342, 0x1f7c,0x03b9, 0x03c9,0x03b9, 0x03ce,0x03b9, 0x03c9,0x0342, 0x03c9,0x03b9,
            0x0066,0x0066, 0x0066,0x0069, 0x0066,0x006c, 0x0073,0x0074, 0x0073,0x0074, 0x0574,0x0576, 0x0574,0x0565,
            0x0574,0x056b, 0x057e,0x0576, 0x0574,0x056d, 0x0073,0x0073
        };
        static const unsigned FOLD_MAP_3[] = {
            S(0x0390), S(0x03b0), S(0x1f52), S(0x1f54), S(0x1f56), S(0x1fb7), S(0x1fc7), S(0x1fd2), S(0x1fd3),
            S(0x1fd7), S(0x1fe2), S(0x1fe3), S(0x1fe7), S(0x1ff7), S(0xfb03), S(0xfb04)
        };
        static const unsigned FOLD_MAP_3_DATA[] = {
            0x03b9,0x0308,0x0301, 0x03c5,0x0308,0x0301, 0x03c5,0x0313,0x0300, 0x03c5,0x0313,0x0301,
            0x03c5,0x0313,0x0342, 0x03b1,0x0342,0x03b9, 0x03b7,0x0342,0x03b9, 0x03b9,0x0308,0x0300,
            0x03b9,0x0308,0x0301, 0x03b9,0x0308,0x0342, 0x03c5,0x0308,0x0300, 0x03c5,0x0308,0x0301,
            0x03c5,0x0308,0x0342, 0x03c9,0x0342,0x03b9, 0x0066,0x0066,0x0069, 0x0066,0x0066,0x006c
        };
#undef R
#undef S
        static const struct {
            const unsigned* map;
            const unsigned* data;
            size_t map_size;
            unsigned n_codepoints;
        } FOLD_MAP_LIST[] = {
            { FOLD_MAP_1, FOLD_MAP_1_DATA, SIZEOF_ARRAY(FOLD_MAP_1), 1 },
            { FOLD_MAP_2, FOLD_MAP_2_DATA, SIZEOF_ARRAY(FOLD_MAP_2), 2 },
            { FOLD_MAP_3, FOLD_MAP_3_DATA, SIZEOF_ARRAY(FOLD_MAP_3), 3 }
        };

        int i;

        /* ASCII는 변환표를 찾지 않고 바로 처리한다. */
        if(codepoint <= 0x7f) {
            info->codepoints[0] = codepoint;
            if(ISUPPER_(codepoint))
                info->codepoints[0] += 'a' - 'A';
            info->n_codepoints = 1;
            return;
        }

        /* 결과 길이별 표에서 해당 코드 포인트를 찾는다. */
        for(i = 0; i < (int) SIZEOF_ARRAY(FOLD_MAP_LIST); i++) {
            int index;

            index = md_unicode_bsearch__(codepoint, FOLD_MAP_LIST[i].map, FOLD_MAP_LIST[i].map_size);
            if(index >= 0) {
                /* 찾은 칸에 대응하는 변환 결과를 복사한다. */
                unsigned n_codepoints = FOLD_MAP_LIST[i].n_codepoints;
                const unsigned* map = FOLD_MAP_LIST[i].map;
                const unsigned* codepoints = FOLD_MAP_LIST[i].data + (index * n_codepoints);

                memcpy(info->codepoints, codepoints, sizeof(unsigned) * n_codepoints);
                info->n_codepoints = n_codepoints;

                if(FOLD_MAP_LIST[i].map[index] != codepoint) {
                    /* 범위를 한 항목으로 압축한 경우에는 시작점에서 떨어진 거리로 실제
                     * 결과를 보정한다. */
                    if((map[index] & 0x00ffffff)+1 == codepoints[0]) {
                        /* 대문자와 소문자가 한 글자씩 번갈아 나오는 범위 */
                        info->codepoints[0] = codepoint + ((codepoint & 0x1) == (map[index] & 0x1) ? 1 : 0);
                    } else {
                        /* 입력 구간과 출력 구간이 일대일로 대응하는 범위 */
                        info->codepoints[0] += (codepoint - (map[index] & 0x00ffffff));
                    }
                }

                return;
            }
        }

        /* 대응하는 변환이 없으면 원래 글자 하나를 그대로 쓴다. */
        info->codepoints[0] = codepoint;
        info->n_codepoints = 1;
    }
#endif


#if defined MD4C_USE_UTF16
    #define IS_UTF16_SURROGATE_HI(word)     (((WORD)(word) & 0xfc00) == 0xd800)
    #define IS_UTF16_SURROGATE_LO(word)     (((WORD)(word) & 0xfc00) == 0xdc00)
    #define UTF16_DECODE_SURROGATE(hi, lo)  (0x10000 + ((((unsigned)(hi) & 0x3ff) << 10) | (((unsigned)(lo) & 0x3ff) << 0)))

    /* UTF-16의 상위·하위 서로게이트가 짝을 이루면 두 코드 단위를 한 코드 포인트로
     * 합친다. */
    static unsigned
    md_decode_utf16le__(const CHAR* str, SZ str_size, SZ* p_size)
    {
        if(IS_UTF16_SURROGATE_HI(str[0])) {
            if(1 < str_size && IS_UTF16_SURROGATE_LO(str[1])) {
                if(p_size != NULL)
                    *p_size = 2;
                return UTF16_DECODE_SURROGATE(str[0], str[1]);
            }
        }

        if(p_size != NULL)
            *p_size = 1;
        return str[0];
    }

    /* 구분자 앞의 글자가 서로게이트 쌍일 수 있으므로 뒤에서부터 경계를 확인한다. */
    static unsigned
    md_decode_utf16le_before__(MD_CTX* ctx, OFF off)
    {
        if(off > 2 && IS_UTF16_SURROGATE_HI(CH(off-2)) && IS_UTF16_SURROGATE_LO(CH(off-1)))
            return UTF16_DECODE_SURROGATE(CH(off-2), CH(off-1));

        return CH(off-1);
    }

    /* 공백 문자는 모두 UTF-16 한 단위에 들어가므로 따로 디코딩할 필요가 없다. */
    #define ISUNICODEWHITESPACE_(codepoint) md_is_unicode_whitespace__(codepoint)
    #define ISUNICODEWHITESPACE(off)        md_is_unicode_whitespace__(CH(off))
    #define ISUNICODEWHITESPACEBEFORE(off)  md_is_unicode_whitespace__(CH((off)-1))

    #define ISUNICODEPUNCT(off)             md_is_unicode_punct__(md_decode_utf16le__(STR(off), ctx->size - (off), NULL))
    #define ISUNICODEPUNCTBEFORE(off)       md_is_unicode_punct__(md_decode_utf16le_before__(ctx, off))

    static inline int
    md_decode_unicode(const CHAR* str, OFF off, SZ str_size, SZ* p_char_size)
    {
        return md_decode_utf16le__(str+off, str_size-off, p_char_size);
    }
#elif defined MD4C_USE_UTF8
    #define IS_UTF8_LEAD1(byte)     ((unsigned char)(byte) <= 0x7f)
    #define IS_UTF8_LEAD2(byte)     (((unsigned char)(byte) & 0xe0) == 0xc0)
    #define IS_UTF8_LEAD3(byte)     (((unsigned char)(byte) & 0xf0) == 0xe0)
    #define IS_UTF8_LEAD4(byte)     (((unsigned char)(byte) & 0xf8) == 0xf0)
    #define IS_UTF8_TAIL(byte)      (((unsigned char)(byte) & 0xc0) == 0x80)

    /* UTF-8 첫 바이트와 뒤따르는 바이트를 확인해 코드 포인트와 소비한 바이트 수를
     * 구한다. */
    static unsigned
    md_decode_utf8__(const CHAR* str, SZ str_size, SZ* p_size)
    {
        if(!IS_UTF8_LEAD1(str[0])) {
            if(IS_UTF8_LEAD2(str[0])) {
                if(1 < str_size && IS_UTF8_TAIL(str[1])) {
                    if(p_size != NULL)
                        *p_size = 2;

                    return (((unsigned int)str[0] & 0x1f) << 6) |
                           (((unsigned int)str[1] & 0x3f) << 0);
                }
            } else if(IS_UTF8_LEAD3(str[0])) {
                if(2 < str_size && IS_UTF8_TAIL(str[1]) && IS_UTF8_TAIL(str[2])) {
                    if(p_size != NULL)
                        *p_size = 3;

                    return (((unsigned int)str[0] & 0x0f) << 12) |
                           (((unsigned int)str[1] & 0x3f) << 6) |
                           (((unsigned int)str[2] & 0x3f) << 0);
                }
            } else if(IS_UTF8_LEAD4(str[0])) {
                if(3 < str_size && IS_UTF8_TAIL(str[1]) && IS_UTF8_TAIL(str[2]) && IS_UTF8_TAIL(str[3])) {
                    if(p_size != NULL)
                        *p_size = 4;

                    return (((unsigned int)str[0] & 0x07) << 18) |
                           (((unsigned int)str[1] & 0x3f) << 12) |
                           (((unsigned int)str[2] & 0x3f) << 6) |
                           (((unsigned int)str[3] & 0x3f) << 0);
                }
            }
        }

        if(p_size != NULL)
            *p_size = 1;
        return (unsigned) str[0];
    }

    /* 바로 앞 글자를 판별할 때는 UTF-8 연속 바이트를 거슬러 올라가 첫 바이트를 찾는다. */
    static unsigned
    md_decode_utf8_before__(MD_CTX* ctx, OFF off)
    {
        if(!IS_UTF8_LEAD1(CH(off-1))) {
            if(off > 1 && IS_UTF8_LEAD2(CH(off-2)) && IS_UTF8_TAIL(CH(off-1)))
                return (((unsigned int)CH(off-2) & 0x1f) << 6) |
                       (((unsigned int)CH(off-1) & 0x3f) << 0);

            if(off > 2 && IS_UTF8_LEAD3(CH(off-3)) && IS_UTF8_TAIL(CH(off-2)) && IS_UTF8_TAIL(CH(off-1)))
                return (((unsigned int)CH(off-3) & 0x0f) << 12) |
                       (((unsigned int)CH(off-2) & 0x3f) << 6) |
                       (((unsigned int)CH(off-1) & 0x3f) << 0);

            if(off > 3 && IS_UTF8_LEAD4(CH(off-4)) && IS_UTF8_TAIL(CH(off-3)) && IS_UTF8_TAIL(CH(off-2)) && IS_UTF8_TAIL(CH(off-1)))
                return (((unsigned int)CH(off-4) & 0x07) << 18) |
                       (((unsigned int)CH(off-3) & 0x3f) << 12) |
                       (((unsigned int)CH(off-2) & 0x3f) << 6) |
                       (((unsigned int)CH(off-1) & 0x3f) << 0);
        }

        return (unsigned) CH(off-1);
    }

    #define ISUNICODEWHITESPACE_(codepoint) md_is_unicode_whitespace__(codepoint)
    #define ISUNICODEWHITESPACE(off)        md_is_unicode_whitespace__(md_decode_utf8__(STR(off), ctx->size - (off), NULL))
    #define ISUNICODEWHITESPACEBEFORE(off)  md_is_unicode_whitespace__(md_decode_utf8_before__(ctx, off))

    #define ISUNICODEPUNCT(off)             md_is_unicode_punct__(md_decode_utf8__(STR(off), ctx->size - (off), NULL))
    #define ISUNICODEPUNCTBEFORE(off)       md_is_unicode_punct__(md_decode_utf8_before__(ctx, off))

    static inline unsigned
    md_decode_unicode(const CHAR* str, OFF off, SZ str_size, SZ* p_char_size)
    {
        return md_decode_utf8__(str+off, str_size-off, p_char_size);
    }
#else
    /* ASCII 전용 빌드에서는 한 바이트가 곧 한 문자다. */
    #define ISUNICODEWHITESPACE_(codepoint) ISWHITESPACE_(codepoint)
    #define ISUNICODEWHITESPACE(off)        ISWHITESPACE(off)
    #define ISUNICODEWHITESPACEBEFORE(off)  ISWHITESPACE((off)-1)

    #define ISUNICODEPUNCT(off)             ISPUNCT(off)
    #define ISUNICODEPUNCTBEFORE(off)       ISPUNCT((off)-1)

    static inline void
    md_get_unicode_fold_info(unsigned codepoint, MD_UNICODE_FOLD_INFO* info)
    {
        info->codepoints[0] = codepoint;
        if(ISUPPER_(codepoint))
            info->codepoints[0] += 'a' - 'A';
        info->n_codepoints = 1;
    }

    static inline unsigned
    md_decode_unicode(const CHAR* str, OFF off, SZ str_size, SZ* p_size)
    {
        MD_UNUSED(str_size);
        *p_size = 1;
        return (unsigned) str[off];
    }
#endif


/**********************************
 *** 여러 줄에 걸친 문자열 처리 ***
 **********************************/

/* [beg, end) 구간에서 각 줄의 본문만 복사하고 줄바꿈을 지정한 문자로 바꾼다. 호출자가
 * 출력 버퍼를 준비해야 하며 end - beg개 문자면 충분하다. */
static void
md_merge_lines(MD_CTX* ctx, OFF beg, OFF end, const MD_LINE* lines, MD_SIZE n_lines,
               CHAR line_break_replacement_char, CHAR* buffer, SZ* p_size)
{
    CHAR* ptr = buffer;
    int line_index = 0;
    OFF off = beg;

    MD_UNUSED(n_lines);

    while(1) {
        const MD_LINE* line = &lines[line_index];
        OFF line_end = line->end;
        if(end < line_end)
            line_end = end;

        while(off < line_end) {
            *ptr = CH(off);
            ptr++;
            off++;
        }

        if(off >= end) {
            *p_size = (MD_SIZE)(ptr - buffer);
            return;
        }

        *ptr = line_break_replacement_char;
        ptr++;

        line_index++;
        off = lines[line_index].beg;
    }
}

/* 결과 버퍼까지 할당한 뒤 md_merge_lines()로 본문을 합친다. */
static int
md_merge_lines_alloc(MD_CTX* ctx, OFF beg, OFF end, const MD_LINE* lines, MD_SIZE n_lines,
                    CHAR line_break_replacement_char, CHAR** p_str, SZ* p_size)
{
    CHAR* buffer;

    buffer = (CHAR*) malloc(sizeof(CHAR) * (end - beg));
    if(buffer == NULL) {
        MD_LOG("malloc() failed.");
        return -1;
    }

    md_merge_lines(ctx, beg, end, lines, n_lines,
                line_break_replacement_char, buffer, p_size);

    *p_str = buffer;
    return 0;
}

/* 유니코드 공백이 끝나는 위치까지 글자 단위로 전진한다. */
static OFF
md_skip_unicode_whitespace(const CHAR* label, OFF off, SZ size)
{
    SZ char_size;
    unsigned codepoint;

    while(off < size) {
        codepoint = md_decode_unicode(label, off, size, &char_size);
        if(!ISUNICODEWHITESPACE_(codepoint)  &&  !ISNEWLINE_(label[off]))
            break;
        off += char_size;
    }

    return off;
}


/***********************************
 *** 마크다운에 포함된 HTML 인식 ***
 ***********************************/

/* 인라인에서는 여러 줄에 걸친 태그를 허용한다. 유형 7의 HTML 블록이 시작하는지 검사할
 * 때는 태그 전체가 한 줄 안에서 끝나야 한다. */
static int
md_is_html_tag(MD_CTX* ctx, const MD_LINE* lines, MD_SIZE n_lines, OFF beg, OFF max_end, OFF* p_end)
{
    int attr_state;
    OFF off = beg;
    OFF line_end = (n_lines > 0) ? lines[0].end : ctx->size;
    MD_SIZE line_index = 0;

    MD_ASSERT(CH(beg) == _T('<'));

    if(off + 1 >= line_end)
        return false;
    off++;

    /* 속성은 직전에 읽은 문자에 따라 다음에 올 수 있는 문자가 달라진다.
     * -1은 속성 금지, 0은 공백 대기, 1은 속성 이름을 읽을 수 있는 상태다.
     * 2는 속성 이름 뒤, 3은 등호 뒤라서 반드시 값이 와야 한다.
     * 41, 42, 43은 각각 따옴표 없는 값, 작은따옴표 안, 큰따옴표 안을 읽는 중이다. */
    attr_state = 0;

    if(CH(off) == _T('/')) {
        /* 닫는 태그에는 속성을 붙일 수 없다. */
        attr_state = -1;
        off++;
    }

    /* 태그 이름을 읽는다. */
    if(off >= line_end  ||  !ISALPHA(off))
        return false;
    off++;
    while(off < line_end  &&  (ISALNUM(off)  ||  CH(off) == _T('-')))
        off++;

    /* 여는 태그에만 속성과 마지막 슬래시를 허용한다. 두 종류 모두 '>'로 끝난다. */
    while(1) {
        while(off < line_end  &&  !ISNEWLINE(off)) {
            if(attr_state > 40) {
                if(attr_state == 41 && (ISBLANK(off) || ISANYOF(off, _T("\"'=<>`")))) {
                    attr_state = 0;
                    off--;  /* 바뀐 상태에서 이 문자를 다시 검사한다. */
                } else if((attr_state == 42 && CH(off) == _T('\'')) ||
                        (attr_state == 43 && CH(off) == _T('"'))) {
                    attr_state = 0;
                }
                off++;
            } else if(ISWHITESPACE(off)) {
                if(attr_state == 0)
                    attr_state = 1;
                off++;
            } else if(attr_state <= 2 && CH(off) == _T('>')) {
                /* 태그가 끝났다. */
                goto done;
            } else if(attr_state <= 2 && CH(off) == _T('/') && off+1 < line_end && CH(off+1) == _T('>')) {
                /* '/>'로 끝나는 태그다. */
                off++;
                goto done;
            } else if((attr_state == 1 || attr_state == 2) && (ISALPHA(off) || CH(off) == _T('_') || CH(off) == _T(':'))) {
                off++;
                /* 속성 이름이 시작된다. */
                while(off < line_end && (ISALNUM(off) || ISANYOF(off, _T("_.:-"))))
                    off++;
                attr_state = 2;
            } else if(attr_state == 2 && CH(off) == _T('=')) {
                /* 속성 이름과 값 사이의 등호다. */
                off++;
                attr_state = 3;
            } else if(attr_state == 3) {
                /* 속성값의 첫 문자로 인용 방식을 결정한다. */
                if(CH(off) == _T('"'))
                    attr_state = 43;
                else if(CH(off) == _T('\''))
                    attr_state = 42;
                else if(!ISANYOF(off, _T("\"'=<>`"))  &&  !ISNEWLINE(off))
                    attr_state = 41;
                else
                    return false;
                off++;
            } else {
                /* 현재 상태에서 허용하지 않는 문자다. */
                return false;
            }
        }

        /* 유형 7의 HTML 블록은 첫 줄에서 태그가 완성되어야 한다. */
        if(n_lines == 0)
            return false;

        line_index++;
        if(line_index >= n_lines)
            return false;

        off = lines[line_index].beg;
        line_end = lines[line_index].end;

        if(attr_state == 0  ||  attr_state == 41)
            attr_state = 1;

        if(off >= max_end)
            return false;
    }

done:
    if(off >= max_end)
        return false;

    *p_end = off+1;
    return true;
}

/* HTML 구문별 종료 문자열을 찾는다. 검색한 범위를 기억해 다음 후보가 같은 부분을 다시
 * 훑지 않게 한다. */
static int
md_scan_for_html_closer(MD_CTX* ctx, const MD_CHAR* str, MD_SIZE len,
                        const MD_LINE* lines, MD_SIZE n_lines,
                        OFF beg, OFF max_end, OFF* p_end,
                        OFF* p_scan_horizon)
{
    OFF off = beg;
    MD_SIZE line_index = 0;

    if(off < *p_scan_horizon  &&  *p_scan_horizon >= max_end - len) {
        /* max_end까지 이미 조사했으므로 이 범위에는 종료 기호가 없다. */
        return false;
    }

    while(true) {
        while(off + len <= lines[line_index].end  &&  off + len <= max_end) {
            if(md_ascii_eq(STR(off), str, len)) {
                /* 종료 기호를 포함한 다음 위치를 돌려준다. */
                *p_end = off + len;
                return true;
            }
            off++;
        }

        line_index++;
        if(off >= max_end  ||  line_index >= n_lines) {
            /* 끝까지 찾지 못한 범위를 기록한다. */
            *p_scan_horizon = off;
            return false;
        }

        off = lines[line_index].beg;
    }
}

/* HTML 주석을 여는 문자열과 닫는 문자열을 차례로 검사한다. */
static int
md_is_html_comment(MD_CTX* ctx, const MD_LINE* lines, MD_SIZE n_lines, OFF beg, OFF max_end, OFF* p_end)
{
    OFF off = beg;

    MD_ASSERT(CH(beg) == _T('<'));

    if(off + 4 >= lines[0].end)
        return false;
    if(CH(off+1) != _T('!')  ||  CH(off+2) != _T('-')  ||  CH(off+3) != _T('-'))
        return false;

    /* 짧은 주석인 "<!-->"와 "<!--->"도 허용하도록 "<!"만 건너뛴다. */
    off += 2;

    /* 일반적인 주석 종료 문자열 "-->"를 찾는다. */
    return md_scan_for_html_closer(ctx, _T("-->"), 3,
                lines, n_lines, off, max_end, p_end, &ctx->html_comment_horizon);
}

/* 처리 명령은 '<?'에서 시작하여 '?>'에서 끝난다. */
static int
md_is_html_processing_instruction(MD_CTX* ctx, const MD_LINE* lines, MD_SIZE n_lines, OFF beg, OFF max_end, OFF* p_end)
{
    OFF off = beg;

    if(off + 2 >= lines[0].end)
        return false;
    if(CH(off+1) != _T('?'))
        return false;
    off += 2;

    return md_scan_for_html_closer(ctx, _T("?>"), 2,
                lines, n_lines, off, max_end, p_end, &ctx->html_proc_instr_horizon);
}

/* HTML 선언의 시작과 선언 이름을 확인하고 끝의 '>'를 찾는다. */
static int
md_is_html_declaration(MD_CTX* ctx, const MD_LINE* lines, MD_SIZE n_lines, OFF beg, OFF max_end, OFF* p_end)
{
    OFF off = beg;

    if(off + 2 >= lines[0].end)
        return false;
    if(CH(off+1) != _T('!'))
        return false;
    off += 2;

    /* 선언 이름은 영문자로 시작한다. */
    if(off >= lines[0].end  ||  !ISALPHA(off))
        return false;
    off++;
    while(off < lines[0].end  &&  ISALPHA(off))
        off++;

    return md_scan_for_html_closer(ctx, _T(">"), 1,
                lines, n_lines, off, max_end, p_end, &ctx->html_decl_horizon);
}

/* CDATA는 내부의 태그처럼 보이는 문자도 종료 기호 ']]>'까지 한 덩어리로 읽는다. */
static int
md_is_html_cdata(MD_CTX* ctx, const MD_LINE* lines, MD_SIZE n_lines, OFF beg, OFF max_end, OFF* p_end)
{
    static const CHAR open_str[] = _T("<![CDATA[");
    static const SZ open_size = SIZEOF_ARRAY(open_str) - 1;

    OFF off = beg;

    if(off + open_size >= lines[0].end)
        return false;
    if(memcmp(STR(off), open_str, open_size * sizeof(CHAR)) != 0)
        return false;
    off += open_size;

    return md_scan_for_html_closer(ctx, _T("]]>"), 3,
                lines, n_lines, off, max_end, p_end, &ctx->html_cdata_horizon);
}

/* 가능한 HTML 구문 중 하나라도 완성되면 그 구간을 마크다운 해석에서 제외한다. */
static int
md_is_html_any(MD_CTX* ctx, const MD_LINE* lines, MD_SIZE n_lines, OFF beg, OFF max_end, OFF* p_end)
{
    MD_ASSERT(CH(beg) == _T('<'));
    return (md_is_html_tag(ctx, lines, n_lines, beg, max_end, p_end)  ||
            md_is_html_comment(ctx, lines, n_lines, beg, max_end, p_end)  ||
            md_is_html_processing_instruction(ctx, lines, n_lines, beg, max_end, p_end)  ||
            md_is_html_declaration(ctx, lines, n_lines, beg, max_end, p_end)  ||
            md_is_html_cdata(ctx, lines, n_lines, beg, max_end, p_end));
}


/******************************
 *** 문자 참조(엔티티) 인식 ***
 ******************************/

/* 16진수 문자 참조는 숫자를 1~6자리까지 허용한다. */
static int
md_is_hex_entity_contents(MD_CTX* ctx, const CHAR* text, OFF beg, OFF max_end, OFF* p_end)
{
    OFF off = beg;
    MD_UNUSED(ctx);

    while(off < max_end  &&  ISXDIGIT_(text[off])  &&  off - beg <= 8)
        off++;

    if(1 <= off - beg  &&  off - beg <= 6) {
        *p_end = off;
        return true;
    } else {
        return false;
    }
}

/* 10진수 문자 참조는 숫자를 1~7자리까지 허용한다. */
static int
md_is_dec_entity_contents(MD_CTX* ctx, const CHAR* text, OFF beg, OFF max_end, OFF* p_end)
{
    OFF off = beg;
    MD_UNUSED(ctx);

    while(off < max_end  &&  ISDIGIT_(text[off])  &&  off - beg <= 8)
        off++;

    if(1 <= off - beg  &&  off - beg <= 7) {
        *p_end = off;
        return true;
    } else {
        return false;
    }
}

/* 이름은 영문자로 시작하고 영숫자가 이어지는 2~48자다. 실제 이름의 등록 여부는 렌더러가
 * 판단한다. */
static int
md_is_named_entity_contents(MD_CTX* ctx, const CHAR* text, OFF beg, OFF max_end, OFF* p_end)
{
    OFF off = beg;
    MD_UNUSED(ctx);

    if(off < max_end  &&  ISALPHA_(text[off]))
        off++;
    else
        return false;

    while(off < max_end  &&  ISALNUM_(text[off])  &&  off - beg <= 48)
        off++;

    if(2 <= off - beg  &&  off - beg <= 48) {
        *p_end = off;
        return true;
    } else {
        return false;
    }
}

/* '&' 다음의 접두사로 숫자 참조와 이름 참조를 구분한다. 끝에 세미콜론까지 있어야 하나의
 * 엔티티다. */
static int
md_is_entity_str(MD_CTX* ctx, const CHAR* text, OFF beg, OFF max_end, OFF* p_end)
{
    int is_contents;
    OFF off = beg;

    MD_ASSERT(text[off] == _T('&'));
    off++;

    if(off+2 < max_end  &&  text[off] == _T('#')  &&  (text[off+1] == _T('x') || text[off+1] == _T('X')))
        is_contents = md_is_hex_entity_contents(ctx, text, off+2, max_end, &off);
    else if(off+1 < max_end  &&  text[off] == _T('#'))
        is_contents = md_is_dec_entity_contents(ctx, text, off+1, max_end, &off);
    else
        is_contents = md_is_named_entity_contents(ctx, text, off, max_end, &off);

    if(is_contents  &&  off < max_end  &&  text[off] == _T(';')) {
        *p_end = off+1;
        return true;
    } else {
        return false;
    }
}

/* 문서 안의 엔티티도 별도 문자열을 검사할 때와 같은 규칙으로 판별한다. */
static inline int
md_is_entity(MD_CTX* ctx, OFF beg, OFF max_end, OFF* p_end)
{
    return md_is_entity_str(ctx, ctx->text, beg, max_end, p_end);
}


/********************************************
 *** 링크 주소와 제목 등 속성 문자열 구성 ***
 ********************************************/

/* 속성을 완성하기까지 사용할 작업 공간이다. 단순한 문자열에는 구조체 안의 작은 배열만
 * 빌려 쓴다. */
typedef struct MD_ATTRIBUTE_BUILD_tag MD_ATTRIBUTE_BUILD;
struct MD_ATTRIBUTE_BUILD_tag {
    CHAR* text;
    MD_TEXTTYPE* substr_types;
    OFF* substr_offsets;
    SZ substr_count;
    SZ substr_alloc;
    MD_TEXTTYPE trivial_types[1];
    OFF trivial_offsets[2];
};


#define MD_BUILD_ATTR_NO_ESCAPES    0x0001

/* 속성의 각 조각에 텍스트 종류와 시작 위치를 기록한다. 다음 조각의 시작 위치가 곧 현재
 * 조각의 끝이다. */
static int
md_build_attr_append_substr(MD_CTX* ctx, MD_ATTRIBUTE_BUILD* build,
                            MD_TEXTTYPE type, OFF off)
{
    if(build->substr_count >= build->substr_alloc) {
        MD_TEXTTYPE* new_substr_types;
        OFF* new_substr_offsets;
        SZ new_alloc = (build->substr_alloc > 0
                ? build->substr_alloc + build->substr_alloc / 2
                : 8);

        new_substr_types = (MD_TEXTTYPE*) realloc(build->substr_types,
                                    new_alloc * sizeof(MD_TEXTTYPE));
        if(new_substr_types == NULL) {
            MD_LOG("realloc() failed.");
            return -1;
        }
        build->substr_types = new_substr_types;

        /* 마지막 조각의 끝(raw_size)을 쓸 칸을 하나 더 확보한다. */
        new_substr_offsets = (OFF*) realloc(build->substr_offsets,
                                    (new_alloc+1) * sizeof(OFF));
        if(new_substr_offsets == NULL) {
            MD_LOG("realloc() failed.");
            return -1;
        }
        build->substr_offsets = new_substr_offsets;
        build->substr_alloc = new_alloc;
    }

    build->substr_types[build->substr_count] = type;
    build->substr_offsets[build->substr_count] = off;
    build->substr_count++;
    return 0;
}

/* 속성을 만들다가 중단된 경우까지 고려해 소유한 버퍼만 반환한다. */
static void
md_free_attribute(MD_CTX* ctx, MD_ATTRIBUTE_BUILD* build)
{
    MD_UNUSED(ctx);

    /* 단순한 속성은 호출자의 메모리를 그대로 참조한다. 그 밖에는 할당 도중 실패했더라도
     * 세 포인터를 모두 이 작업 공간에서 관리한다. */
    if(build->substr_types != build->trivial_types) {
        free(build->text);
        free(build->substr_types);
        free(build->substr_offsets);
        build->text = NULL;
        build->substr_types = NULL;
        build->substr_offsets = NULL;
        build->substr_alloc = 0;
        build->substr_count = 0;
    }
}

/* 역슬래시 이스케이프를 풀면서 일반 텍스트, NUL, 엔티티의 경계를 기록해 MD_ATTRIBUTE를
 * 만든다. */
static int
md_build_attribute(MD_CTX* ctx, const CHAR* raw_text, SZ raw_size,
                   unsigned flags, MD_ATTRIBUTE* attr, MD_ATTRIBUTE_BUILD* build)
{
    OFF raw_off, off;
    int is_trivial;
    int ret = 0;

    memset(build, 0, sizeof(MD_ATTRIBUTE_BUILD));

    /* 역슬래시, '&', NUL이 없으면 원문을 그대로 참조해 추가 할당을 피한다. */
    is_trivial = true;
    for(raw_off = 0; raw_off < raw_size; raw_off++) {
        if(ISANYOF3_(raw_text[raw_off], _T('\\'), _T('&'), _T('\0'))) {
            is_trivial = false;
            break;
        }
    }

    if(is_trivial) {
        build->text = (CHAR*) (raw_size ? raw_text : NULL);
        build->substr_types = build->trivial_types;
        build->substr_offsets = build->trivial_offsets;
        build->substr_count = 1;
        build->substr_alloc = 0;
        build->trivial_types[0] = MD_TEXT_NORMAL;
        build->trivial_offsets[0] = 0;
        build->trivial_offsets[1] = raw_size;
        off = raw_size;
    } else {
        build->text = (CHAR*) malloc(raw_size * sizeof(CHAR));
        if(build->text == NULL) {
            MD_LOG("malloc() failed.");
            goto abort;
        }

        raw_off = 0;
        off = 0;

        while(raw_off < raw_size) {
            if(raw_text[raw_off] == _T('\0')) {
                MD_CHECK(md_build_attr_append_substr(ctx, build, MD_TEXT_NULLCHAR, off));
                memcpy(build->text + off, raw_text + raw_off, sizeof(CHAR));
                off++;
                raw_off++;
                continue;
            }

            if(raw_text[raw_off] == _T('&')) {
                OFF ent_end;

                if(md_is_entity_str(ctx, raw_text, raw_off, raw_size, &ent_end)) {
                    MD_CHECK(md_build_attr_append_substr(ctx, build, MD_TEXT_ENTITY, off));
                    memcpy(build->text + off, raw_text + raw_off, (ent_end - raw_off) * sizeof(CHAR));
                    off += ent_end - raw_off;
                    raw_off = ent_end;
                    continue;
                }
            }

            if(build->substr_count == 0  ||  build->substr_types[build->substr_count-1] != MD_TEXT_NORMAL)
                MD_CHECK(md_build_attr_append_substr(ctx, build, MD_TEXT_NORMAL, off));

            if(!(flags & MD_BUILD_ATTR_NO_ESCAPES)  &&
               raw_text[raw_off] == _T('\\')  &&  raw_off+1 < raw_size  &&
               (ISPUNCT_(raw_text[raw_off+1]) || ISNEWLINE_(raw_text[raw_off+1])))
                raw_off++;

            build->text[off++] = raw_text[raw_off++];
        }
        build->substr_offsets[build->substr_count] = off;
    }

    attr->text = build->text;
    attr->size = off;
    attr->substr_offsets = build->substr_offsets;
    attr->substr_types = build->substr_types;
    return 0;

abort:
    md_free_attribute(ctx, build);
    return -1;
}


/****************************************
 *** 레이블로 정의를 찾는 해시 테이블 ***
 ****************************************/

#define MD_FNV1A_BASE       2166136261U
#define MD_FNV1A_PRIME      16777619U

/* 입력 바이트를 하나씩 반영해 FNV-1a 해시를 갱신한다. */
static inline unsigned
md_fnv1a(unsigned base, const void* data, size_t n)
{
    const unsigned char* buf = (const unsigned char*) data;
    unsigned hash = base;
    size_t i;

    for(i = 0; i < n; i++) {
        hash ^= buf[i];
        hash *= MD_FNV1A_PRIME;
    }

    return hash;
}

/* 같은 레이블은 반드시 같은 해시를 가져야 한다. 비교할 때와 마찬가지로 연속된 공백을
 * 하나로 합치고 유니코드 대소문자 차이를 없앤 뒤 해시에 반영한다. */

static unsigned
md_label_hash(const CHAR* label, SZ size)
{
    unsigned hash = MD_FNV1A_BASE;
    OFF off;
    unsigned codepoint;
    int is_whitespace = false;

    off = md_skip_unicode_whitespace(label, 0, size);
    while(off < size) {
        SZ char_size;

        codepoint = md_decode_unicode(label, off, size, &char_size);
        is_whitespace = ISUNICODEWHITESPACE_(codepoint) || ISNEWLINE_(label[off]);

        if(is_whitespace) {
            codepoint = ' ';
            hash = md_fnv1a(hash, &codepoint, sizeof(unsigned));
            off = md_skip_unicode_whitespace(label, off, size);
        } else {
            MD_UNICODE_FOLD_INFO fold_info;

            md_get_unicode_fold_info(codepoint, &fold_info);
            hash = md_fnv1a(hash, fold_info.codepoints, fold_info.n_codepoints * sizeof(unsigned));
            off += char_size;
        }
    }

    return hash;
}

/* 비교할 쪽의 다음 한 글자를 읽어 대소문자 차이를 없앤 결과를 준비한다. */
static OFF
md_label_cmp_load_fold_info(const CHAR* label, OFF off, SZ size,
                            MD_UNICODE_FOLD_INFO* fold_info)
{
    unsigned codepoint;
    SZ char_size;

    if(off >= size) {
        /* 레이블 끝도 공백처럼 다룬다. */
        goto whitespace;
    }

    codepoint = md_decode_unicode(label, off, size, &char_size);
    off += char_size;
    if(ISUNICODEWHITESPACE_(codepoint)) {
        /* 공백의 종류와 개수가 달라도 같은 공백 하나로 비교한다. */
        goto whitespace;
    }

    /* 일반 문자는 대소문자 변환표를 적용한다. */
    md_get_unicode_fold_info(codepoint, fold_info);
    return off;

whitespace:
    fold_info->codepoints[0] = _T(' ');
    fold_info->n_codepoints = 1;
    return md_skip_unicode_whitespace(label, off, size);
}

/* 글자 하나의 변환 결과가 여러 코드 포인트일 수 있다. 양쪽의 결과를 따로 소비하며
 * 순서대로 비교한다. */
static int
md_label_cmp(const CHAR* a_label, SZ a_size, const CHAR* b_label, SZ b_size)
{
    OFF a_off;
    OFF b_off;
    MD_UNICODE_FOLD_INFO a_fi = { { 0 }, 0 };
    MD_UNICODE_FOLD_INFO b_fi = { { 0 }, 0 };
    OFF a_fi_off = 0;
    OFF b_fi_off = 0;
    int cmp;

    a_off = md_skip_unicode_whitespace(a_label, 0, a_size);
    b_off = md_skip_unicode_whitespace(b_label, 0, b_size);
    while(a_off < a_size || a_fi_off < a_fi.n_codepoints ||
          b_off < b_size || b_fi_off < b_fi.n_codepoints)
    {
        /* 한쪽의 변환 결과를 모두 소비했으면 그쪽만 다음 글자를 읽는다. */
        if(a_fi_off >= a_fi.n_codepoints) {
            a_fi_off = 0;
            a_off = md_label_cmp_load_fold_info(a_label, a_off, a_size, &a_fi);
        }
        if(b_fi_off >= b_fi.n_codepoints) {
            b_fi_off = 0;
            b_off = md_label_cmp_load_fold_info(b_label, b_off, b_size, &b_fi);
        }

        cmp = b_fi.codepoints[b_fi_off] - a_fi.codepoints[a_fi_off];
        if(cmp != 0)
            return cmp;

        a_fi_off++;
        b_fi_off++;
    }

    return 0;
}

typedef struct MD_LABEL_HASH_LIST_tag MD_LABEL_HASH_LIST;
struct MD_LABEL_HASH_LIST_tag {
    unsigned n_entries;
    unsigned alloc_entries;
    MD_LABEL_HASH_ENTRY* entries[];
};

/* 우선 해시를 비교하고 충돌할 때만 레이블의 실제 내용을 대조한다. */
static int
md_label_hash_entry_cmp(const void* a, const void* b)
{
    const MD_LABEL_HASH_ENTRY* a_entry = *(const MD_LABEL_HASH_ENTRY**)a;
    const MD_LABEL_HASH_ENTRY* b_entry = *(const MD_LABEL_HASH_ENTRY**)b;

    if(a_entry->hash < b_entry->hash)
        return -1;
    else if(a_entry->hash > b_entry->hash)
        return +1;
    else
        return md_label_cmp(a_entry->label, a_entry->label_size,
                    b_entry->label, b_entry->label_size);
}

/* 정렬용 비교 함수는 레이블이 같아도 정의 순서를 구분한다. */
static int
md_label_hash_entry_cmp_for_sort(const void* a, const void* b)
{
    int cmp;

    cmp = md_label_hash_entry_cmp(a, b);

    /* 같은 레이블에서는 문서에 먼저 등장한 정의가 앞에 오게 한다. */
    if(cmp == 0) {
        const MD_LABEL_HASH_ENTRY* a_entry = *(const MD_LABEL_HASH_ENTRY**)a;
        const MD_LABEL_HASH_ENTRY* b_entry = *(const MD_LABEL_HASH_ENTRY**)b;

        if(a_entry < b_entry)
            cmp = -1;
        else if(a_entry > b_entry)
            cmp = +1;
    }

    return cmp;
}

/* 포인터가 정의 배열 밖을 가리키면 여러 정의를 담은 별도 목록이다. */
static int
md_is_complex_label_bucket(MD_LABEL_HASH_TABLE* table, void* bucket)
{
    if(bucket == NULL)
        return false;

    return (MD_LABEL_HASH_ENTRY*) bucket < (MD_LABEL_HASH_ENTRY*) table->defs  ||
           (MD_LABEL_HASH_ENTRY*) bucket >= (MD_LABEL_HASH_ENTRY*)((char*)table->defs + table->n_defs * table->def_size);
}

/* 블록 분석이 끝나 정의 배열의 주소가 고정된 뒤에 검색용 테이블을 만든다. */
static int
md_build_label_hashtable(MD_CTX* ctx, MD_LABEL_HASH_TABLE* table)
{
    unsigned i, j;

    if(table->n_defs == 0)
        return 0;

    table->n_buckets = (table->n_defs * 5) / 4;
    table->buckets = malloc(table->n_buckets * sizeof(void*));
    if(table->buckets == NULL) {
        MD_LOG("malloc() failed.");
        goto abort;
    }
    memset(table->buckets, 0, table->n_buckets * sizeof(void*));

    /* 각 버킷은 비어 있거나(NULL), 정의 하나를 직접 가리키거나, 여러 정의의 포인터를
     * 모은 목록을 가리킨다. */
    for(i = 0; i < table->n_defs; i++) {
        MD_LABEL_HASH_ENTRY* entry = (MD_LABEL_HASH_ENTRY*) ((char*) table->defs + i * table->def_size);
        void** p_bucket = &table->buckets[entry->hash % table->n_buckets];
        MD_LABEL_HASH_LIST* list;

        if(*p_bucket == NULL) {
            /* 첫 항목은 목록을 할당하지 않고 버킷에서 바로 가리킨다. */
            *p_bucket = entry;
            continue;
        }

        if(!md_is_complex_label_bucket(table, *p_bucket))
        {
            /* 이미 하나가 있다. 같은 레이블의 중복 정의인지 다른 레이블의 해시 충돌인지
             * 확인한다. */
            MD_LABEL_HASH_ENTRY* old_entry = (MD_LABEL_HASH_ENTRY*) *p_bucket;

            if(md_label_cmp(entry->label, entry->label_size,
                        old_entry->label, old_entry->label_size) == 0) {
                /* 같은 레이블은 첫 번째 정의만 유효하다. */
                continue;
            }

            /* 서로 다른 항목을 담을 수 있게 목록으로 바꾼다. */
            list = (MD_LABEL_HASH_LIST*) malloc(sizeof(MD_LABEL_HASH_LIST) +
                        2 * sizeof(MD_LABEL_HASH_ENTRY*));
            if(list == NULL) {
                MD_LOG("malloc() failed.");
                goto abort;
            }
            list->entries[0] = old_entry;
            list->entries[1] = entry;
            list->n_entries = 2;
            list->alloc_entries = 2;
            *p_bucket = list;
            continue;
        }

        /* 목록에 추가할 때마다 전체를 훑으면 비싸므로 중복 처리는 정렬 뒤로 미룬다. */
        list = (MD_LABEL_HASH_LIST*) *p_bucket;
        if(list->n_entries >= list->alloc_entries) {
            size_t alloc_entries = list->alloc_entries + list->alloc_entries / 2;
            MD_LABEL_HASH_LIST* list_tmp = (MD_LABEL_HASH_LIST*) realloc(list,
                        sizeof(MD_LABEL_HASH_LIST) + alloc_entries * sizeof(MD_LABEL_HASH_ENTRY*));
            if(list_tmp == NULL) {
                MD_LOG("realloc() failed.");
                goto abort;
            }
            list = list_tmp;
            list->alloc_entries = (unsigned) alloc_entries;
            table->buckets[entry->hash % table->n_buckets] = list;
        }

        list->entries[list->n_entries] = entry;
        list->n_entries++;
    }

    /* 항목이 여러 개인 버킷은 이진 탐색할 수 있도록 정렬한다. */
    for(i = 0; i < table->n_buckets; i++) {
        void* bucket = table->buckets[i];
        MD_LABEL_HASH_LIST* list;

        if(bucket == NULL)
            continue;

        if(!md_is_complex_label_bucket(table, bucket))
            continue;

        list = (MD_LABEL_HASH_LIST*) bucket;
        qsort(list->entries, list->n_entries, sizeof(MD_LABEL_HASH_ENTRY*),
                    md_label_hash_entry_cmp_for_sort);

        /* 중복된 항목은 모두 최초 정의를 가리키게 한다. 이진 탐색이 그중 어느 칸을
         * 찾아도 결과가 같다. */
        for(j = 1; j < list->n_entries; j++) {
            if(md_label_hash_entry_cmp(&list->entries[j-1], &list->entries[j]) == 0)
                list->entries[j] = list->entries[j-1];
        }
    }

    return 0;

abort:
    return -1;
}

/* 별도로 만든 목록과 버킷, 정의 배열을 해제한다. 정의별로 소유한 문자열은 호출자가 먼저
 * 정리한다. */
static void
md_free_label_hashtable(MD_CTX* ctx, MD_LABEL_HASH_TABLE* table)
{
    MD_UNUSED(ctx);

    if(table->buckets != NULL) {
        unsigned i;

        for(i = 0; i < table->n_buckets; i++) {
            void* bucket = table->buckets[i];
            if(md_is_complex_label_bucket(table, bucket))
                free(bucket);
        }

        free(table->buckets);
    }
}

/* 버킷에 항목이 하나면 직접 비교하고 여러 개면 정렬한 목록에서 이진 탐색한다. */
static const MD_LABEL_HASH_ENTRY*
md_lookup_label_hashtable(MD_CTX* ctx, MD_LABEL_HASH_TABLE* table, const CHAR* label, SZ label_size)
{
    unsigned hash;
    void* bucket;

    MD_UNUSED(ctx);

    if(table->n_buckets == 0)
        return NULL;

    hash = md_label_hash(label, label_size);
    bucket = table->buckets[hash % table->n_buckets];

    if(bucket == NULL) {
        return NULL;
    } else if(!md_is_complex_label_bucket(table, bucket)) {
        MD_LABEL_HASH_ENTRY* entry = (MD_LABEL_HASH_ENTRY*) bucket;

        if(entry->hash == hash  &&
           md_label_cmp(entry->label, entry->label_size, label, label_size) == 0)
            return entry;
        else
            return NULL;
    } else {
        MD_LABEL_HASH_LIST* list = (MD_LABEL_HASH_LIST*) bucket;
        MD_LABEL_HASH_ENTRY key_buf;
        const MD_LABEL_HASH_ENTRY* key = &key_buf;
        MD_LABEL_HASH_ENTRY** ret;

        key_buf.label = (CHAR*) label;
        key_buf.label_size = label_size;
        key_buf.hash = hash;

        ret = (MD_LABEL_HASH_ENTRY**) bsearch(&key, list->entries,
                    list->n_entries, sizeof(MD_LABEL_HASH_ENTRY*), md_label_hash_entry_cmp);
        if(ret != NULL)
            return *ret;
        else
            return NULL;
    }
}

/* 정의 배열의 끝에 새 항목을 확보한다. 참조 링크와 각주는 항목 크기가 달라 바이트 단위로
 * 위치를 계산한다. */
static void*
md_add_label_def(MD_CTX* ctx, MD_LABEL_HASH_TABLE* table, const CHAR* label, SZ label_size)
{
    MD_LABEL_HASH_ENTRY* entry;

    if(table->n_defs >= table->alloc_defs) {
        size_t new_alloc_defs;
        void* new_defs;

        new_alloc_defs = (table->alloc_defs > 0
                ? table->alloc_defs + table->alloc_defs / 2
                : 8);
        new_defs = realloc(table->defs, new_alloc_defs * table->def_size);
        if(new_defs == NULL) {
            MD_LOG("realloc() failed.");
            return NULL;
        }

        table->defs = new_defs;
        table->alloc_defs = (unsigned) new_alloc_defs;
    }

    entry = (MD_LABEL_HASH_ENTRY*)((char*)table->defs + table->n_defs * table->def_size);
    memset(entry, 0, table->def_size);
    entry->label = label;
    entry->label_size = label_size;
    entry->hash = md_label_hash(label, label_size);

    table->n_defs++;

    return entry;
}


/**********************
 *** 참조 링크 정의 ***
 **********************/

struct MD_REF_DEF_tag {
    MD_LABEL_HASH_ENTRY entry;
    CHAR* title;
    SZ title_size;
    OFF dest_beg;
    OFF dest_end;
    unsigned char label_needs_free : 1;
    unsigned char title_needs_free : 1;
};

/* 문서에서 모은 참조 링크 정의를 레이블로 찾을 수 있게 색인한다. */
static int
md_build_ref_def_hashtable(MD_CTX* ctx)
{
    return md_build_label_hashtable(ctx, &ctx->ref_def_hashtable);
}

/* 대괄호 안의 레이블과 일치하는 목적지와 제목을 찾는다. */
static const MD_REF_DEF*
md_lookup_ref_def(MD_CTX* ctx, const CHAR* label, SZ label_size)
{
    return (const MD_REF_DEF*) md_lookup_label_hashtable(ctx,
                &ctx->ref_def_hashtable, label, label_size);
}


/*****************************
 *** 각주 정의와 인용 순서 ***
 *****************************/

struct MD_FOOTNOTE_DEF_tag {
    MD_LABEL_HASH_ENTRY entry;
    unsigned int index;         /* 미인용은 0, 첫 인용 순서대로 1부터 부여 */
    unsigned int ref_count;     /* 이 각주를 인용한 횟수 */
    MD_LINE* content_lines;     /* md_free_footnote_defs()에서 해제할 줄 배열 */
    MD_SIZE n_content_lines;
};

/* 각주 이름이 비어 있지 않고 닫는 대괄호까지 이어지는지 검사한다. */
static int
md_is_footnote_label(MD_CTX* ctx, OFF beg, OFF* p_end)
{
    OFF end = beg;

    /* 공백과 중첩 대괄호는 허용하지 않는다. 지나치게 긴 후보는 일찍 포기한다. 관련
     * 논의는 https://github.com/mity/md4c/issues/380 참고. */
    while(end < ctx->size  &&  end - beg <= 75  &&
            !ISWHITESPACE(end)  &&  !ISANYOF2(end, _T('['), _T(']')))
        end++;

    if(end - beg > 0  &&  end < ctx->size  &&  CH(end) == _T(']')) {
        if(p_end != NULL)
            *p_end = end;
        return true;
    } else {
        return false;
    }
}

/* 각주 정의를 저장하면 소비한 줄 수를 반환한다. 정의가 아니면 0, 메모리를 확보하지
 * 못하면 -1을 반환한다. */
static int
md_is_footnote_definition(MD_CTX* ctx, const MD_LINE* lines, MD_SIZE n_lines)
{
    OFF off;
    OFF label_beg, label_end;
    MD_LINE* content_lines = NULL;
    MD_FOOTNOTE_DEF* def;
    MD_SIZE n;
    MD_SIZE n_content_lines;
    int ret = 0;

    /* 호출 전에 첫 줄이 있고 그 줄이 '[^'로 시작하는지 확인했다. */
    MD_ASSERT(n_lines >= 1);
    off = lines[0].beg;
    MD_ASSERT(CH(off) == _T('[')  &&  CH(off+1) == _T('^'));
    off += 2;

    label_beg = off;
    if(!md_is_footnote_label(ctx, label_beg, &off))
        return false;
    label_end = off;

    /* 레이블 끝의 ']'를 확인한다. */
    if(off >= lines[0].end  ||  CH(off) != _T(']'))
        return false;
    off++;

    /* 정의에는 ']' 바로 뒤에 ':'가 와야 한다. */
    if(off >= lines[0].end  ||  CH(off) != _T(':'))
        return false;
    off++;

    /* 첫 줄에서 콜론 뒤의 공백을 건너뛴다. */
    while(off < lines[0].end  &&  ISWHITESPACE(off))
        off++;

    /* GitHub 방식에서는 같은 문단의 나머지 줄도 들여쓰기와 관계없이 각주 본문이다. 빈
     * 줄은 이미 문단을 나눴으므로 여기서는 다음 각주 정의가 시작되는지만 확인한다. */
    n = 1;
    while(n < n_lines) {
        OFF def_off = lines[n].beg;

        if(def_off + 3 < lines[n].end  &&  CH(def_off) == _T('[')  &&  CH(def_off+1) == _T('^')) {
            OFF tmp = def_off + 2;

            while(tmp < lines[n].end  &&  CH(tmp) != _T(']')  &&
                  !ISWHITESPACE(tmp)  &&  CH(tmp) != _T('['))
                tmp++;

            if(tmp > def_off + 2  &&  tmp + 1 < lines[n].end  &&
               CH(tmp) == _T(']')  &&  CH(tmp+1) == _T(':'))
                break;
        }

        n++;
    }

    /* 첫 줄에서는 '[^이름]: ' 부분을 빼고 나머지 줄은 앞 단계에서 정리한 범위를 그대로
     * 저장한다. */
    n_content_lines = (off >= lines[0].end  &&  n > 1) ? n - 1 : n;
    content_lines = (MD_LINE*) malloc(n_content_lines * sizeof(MD_LINE));
    if(content_lines == NULL) {
        MD_LOG("malloc() failed.");
        ret = -1;
        goto abort;
    }

    if(n_content_lines < n) {
        memcpy(content_lines, lines + 1, n_content_lines * sizeof(MD_LINE));
    } else {
        content_lines[0].beg = off;
        content_lines[0].end = lines[0].end;
        if(n > 1)
            memcpy(content_lines + 1, lines + 1, (n - 1) * sizeof(MD_LINE));
    }

    def = (MD_FOOTNOTE_DEF*) md_add_label_def(ctx, &ctx->footnote_hashtable,
                (CHAR*) STR(label_beg), label_end - label_beg);
    if(def == NULL) {
        ret = -1;
        goto abort;
    }
    def->content_lines = content_lines;
    def->n_content_lines = n_content_lines;

    return (int) n;

abort:
    free(content_lines);
    return ret;
}

/* 본문에서 인용한 이름으로 각주 정의를 찾는다. */
static MD_FOOTNOTE_DEF*
md_lookup_footnote_def(MD_CTX* ctx, const CHAR* label, SZ label_size)
{
    return (MD_FOOTNOTE_DEF*) md_lookup_label_hashtable(ctx,
                &ctx->footnote_hashtable, label, label_size);
}

/* 문서 뒤쪽의 각주도 앞에서 참조할 수 있도록 정의를 모두 모은 뒤 색인한다. */
static int
md_build_footnote_def_hashtable(MD_CTX* ctx)
{
    return md_build_label_hashtable(ctx, &ctx->footnote_hashtable);
}

/* 각 정의의 본문 줄 배열을 먼저 해제한 뒤 공통 테이블을 정리한다. */
static void
md_free_footnote_defs(MD_CTX* ctx)
{
    unsigned i;

    md_free_label_hashtable(ctx, &ctx->footnote_hashtable);

    for(i = 0; i < ctx->footnote_hashtable.n_defs; i++)
        free(ctx->footnote_hashtable.footnote_defs[i].content_lines);
    free(ctx->footnote_hashtable.footnote_defs);
}


/****************************************
 *** 링크의 레이블, 목적지, 제목 인식 ***
 ****************************************/

/* 블록 단계의 참조 정의와 인라인 단계의 링크가 같은 문법을 쓰므로 두 단계에서 아래
 * 함수를 공유한다. */

typedef struct MD_LINK_ATTR_tag MD_LINK_ATTR;
struct MD_LINK_ATTR_tag {
    OFF dest_beg;
    OFF dest_end;

    CHAR* title;
    SZ title_size;
    int title_needs_free;
};


/* 대괄호 안의 레이블을 읽는다. 이스케이프된 괄호와 실제 종료 기호를 구별하고 여러 줄에
 * 걸친 범위도 기록한다. */
static int
md_is_link_label(MD_CTX* ctx, const MD_LINE* lines, MD_SIZE n_lines, OFF beg,
                 OFF* p_end, MD_SIZE* p_beg_line_index, MD_SIZE* p_end_line_index,
                 OFF* p_contents_beg, OFF* p_contents_end)
{
    OFF off = beg;
    OFF contents_beg = 0;
    OFF contents_end = 0;
    MD_SIZE line_index = 0;
    int len = 0;

    *p_beg_line_index = 0;

    if(CH(off) != _T('['))
        return false;
    off++;

    while(1) {
        OFF line_end = lines[line_index].end;

        while(off < line_end) {
            if(CH(off) == _T('\\')  &&  off+1 < ctx->size  &&  (ISPUNCT(off+1) || ISNEWLINE(off+1))) {
                if(contents_end == 0) {
                    contents_beg = off;
                    *p_beg_line_index = line_index;
                }
                contents_end = off + 2;
                off += 2;
            } else if(CH(off) == _T('[')) {
                return false;
            } else if(CH(off) == _T(']')) {
                if(contents_beg < contents_end) {
                    /* 레이블의 경계와 끝이 속한 줄을 확정한다. */
                    *p_contents_beg = contents_beg;
                    *p_contents_end = contents_end;
                    *p_end = off+1;
                    *p_end_line_index = line_index;
                    return true;
                } else {
                    /* 공백뿐인 레이블은 인정하지 않는다. */
                    return false;
                }
            } else {
                unsigned codepoint;
                SZ char_size;

                codepoint = md_decode_unicode(ctx->text, off, ctx->size, &char_size);
                if(!ISUNICODEWHITESPACE_(codepoint)) {
                    if(contents_end == 0) {
                        contents_beg = off;
                        *p_beg_line_index = line_index;
                    }
                    contents_end = off + char_size;
                }

                off += char_size;
            }

            len++;
            if(len > 999)
                return false;
        }

        line_index++;
        len++;
        if(line_index < n_lines)
            off = lines[line_index].beg;
        else
            break;
    }

    return false;
}

/* 꺾쇠괄호 안의 목적지는 닫는 '>'를 기준으로 끝을 찾는다. */
static int
md_is_link_destination_A(MD_CTX* ctx, OFF beg, OFF max_end, OFF* p_end,
                         OFF* p_contents_beg, OFF* p_contents_end)
{
    OFF off = beg;

    if(off >= max_end  ||  CH(off) != _T('<'))
        return false;
    off++;

    while(off < max_end) {
        if(CH(off) == _T('\\')  &&  off+1 < max_end  &&  ISPUNCT(off+1)) {
            off += 2;
            continue;
        }

        if(ISNEWLINE(off)  ||  CH(off) == _T('<'))
            return false;

        if(CH(off) == _T('>')) {
            /* 괄호 자체를 제외한 주소의 범위를 돌려준다. */
            *p_contents_beg = beg+1;
            *p_contents_end = off;
            *p_end = off+1;
            return true;
        }

        off++;
    }

    return false;
}

/* 꺾쇠괄호 없는 주소는 공백이나 바깥쪽 닫는 괄호 앞에서 끝난다. */
static int
md_is_link_destination_B(MD_CTX* ctx, OFF beg, OFF max_end, OFF* p_end,
                         OFF* p_contents_beg, OFF* p_contents_end)
{
    OFF off = beg;
    int parenthesis_level = 0;

    while(off < max_end) {
        if(CH(off) == _T('\\')  &&  off+1 < max_end  &&  ISPUNCT(off+1)) {
            off += 2;
            continue;
        }

        if(ISCNTRLORWHITESPACE(off))
            break;

        /* 주소에 포함된 괄호는 이스케이프되지 않았다면 짝이 맞아야 한다. 중첩 깊이는
         * 32단계로 제한한다. */
        if(CH(off) == _T('(')) {
            parenthesis_level++;
            if(parenthesis_level > 32)
                return false;
        } else if(CH(off) == _T(')')) {
            if(parenthesis_level == 0)
                break;
            parenthesis_level--;
        }

        off++;
    }

    if(parenthesis_level != 0  ||  off == beg)
        return false;

    /* 목적지 구간을 확정한다. */
    *p_contents_beg = beg;
    *p_contents_end = off;
    *p_end = off;
    return true;
}

/* 첫 문자가 '<'인지에 따라 주소를 읽는 방식을 고른다. */
static inline int
md_is_link_destination(MD_CTX* ctx, OFF beg, OFF max_end, OFF* p_end,
                       OFF* p_contents_beg, OFF* p_contents_end)
{
    if(CH(beg) == _T('<'))
        return md_is_link_destination_A(ctx, beg, max_end, p_end, p_contents_beg, p_contents_end);
    else
        return md_is_link_destination_B(ctx, beg, max_end, p_end, p_contents_beg, p_contents_end);
}

/* 링크 주소 뒤에서 선택적인 제목을 읽는다. 제목 안의 줄바꿈도 추적한다. */
static int
md_is_link_title(MD_CTX* ctx, const MD_LINE* lines, MD_SIZE n_lines, OFF beg,
                 OFF* p_end, MD_SIZE* p_beg_line_index, MD_SIZE* p_end_line_index,
                 OFF* p_contents_beg, OFF* p_contents_end)
{
    OFF off = beg;
    CHAR closer_char;
    MD_SIZE line_index = 0;

    /* 제목 앞의 공백에는 줄바꿈이 한 번까지 올 수 있다. */
    while(off < lines[line_index].end  &&  ISWHITESPACE(off))
        off++;
    if(off >= lines[line_index].end) {
        line_index++;
        if(line_index >= n_lines)
            return false;
        off = lines[line_index].beg;
    }
    if(off == beg)
        return false;

    *p_beg_line_index = line_index;

    /* 첫 문자가 작은따옴표, 큰따옴표, 여는 괄호 중 무엇인지에 따라 종료 문자가 정해진다. */
    switch(CH(off)) {
        case _T('"'):   closer_char = _T('"'); break;
        case _T('\''):  closer_char = _T('\''); break;
        case _T('('):   closer_char = _T(')'); break;
        default:        return false;
    }
    off++;

    *p_contents_beg = off;

    while(line_index < n_lines) {
        OFF line_end = lines[line_index].end;

        while(off < line_end) {
            if(CH(off) == _T('\\')  &&  off+1 < ctx->size  &&  (ISPUNCT(off+1) || ISNEWLINE(off+1))) {
                off++;
            } else if(CH(off) == closer_char) {
                /* 따옴표나 괄호를 뺀 제목의 범위를 기록한다. */
                *p_contents_end = off;
                *p_end = off+1;
                *p_end_line_index = line_index;
                return true;
            } else if(closer_char == _T(')')  &&  CH(off) == _T('(')) {
                /* 괄호로 감싼 제목 안의 '('는 역슬래시로 이스케이프해야 한다. */
                return false;
            }

            off++;
        }

        line_index++;
    }

    return false;
}

/* 문단 첫머리에서 '[이름]: 주소 "제목"' 형식의 정의를 읽어 저장한다. 성공하면 사용한 줄
 * 수, 정의가 아니면 0, 할당 오류가 나면 -1을 돌려준다. */
static int
md_is_link_reference_definition(MD_CTX* ctx, const MD_LINE* lines, MD_SIZE n_lines)
{
    OFF label_contents_beg;
    OFF label_contents_end;
    MD_SIZE label_contents_line_index;
    int label_is_multiline = false;
    OFF dest_contents_beg;
    OFF dest_contents_end;
    OFF title_contents_beg;
    OFF title_contents_end;
    MD_SIZE title_contents_line_index;
    int title_is_multiline = false;
    OFF off;
    MD_SIZE line_index = 0;
    MD_SIZE tmp_line_index;
    MD_REF_DEF* def = NULL;
    int ret = 0;

    /* 대괄호 안에서 참조 이름을 읽는다. */
    if(!md_is_link_label(ctx, lines, n_lines, lines[0].beg,
                &off, &label_contents_line_index, &line_index,
                &label_contents_beg, &label_contents_end))
        return false;
    label_is_multiline = (label_contents_line_index != line_index);

    /* 바로 뒤의 콜론이 정의와 일반 참조를 구분한다. */
    if(off >= lines[line_index].end  ||  CH(off) != _T(':'))
        return false;
    off++;

    /* 공백을 건너뛰되 줄바꿈은 한 번만 허용한다. */
    while(off < lines[line_index].end  &&  ISWHITESPACE(off))
        off++;
    if(off >= lines[line_index].end) {
        line_index++;
        if(line_index >= n_lines)
            return false;
        off = lines[line_index].beg;
    }

    /* 참조할 주소를 읽는다. */
    if(!md_is_link_destination(ctx, off, lines[line_index].end,
                &off, &dest_contents_beg, &dest_contents_end))
        return false;

    /* 제목은 선택 사항이다. 제목 뒤에 같은 줄의 다른 내용이 있으면 제목으로 보지 않는다. */
    if(md_is_link_title(ctx, lines + line_index, n_lines - line_index, off,
                &off, &title_contents_line_index, &tmp_line_index,
                &title_contents_beg, &title_contents_end)
        &&  off >= lines[line_index + tmp_line_index].end)
    {
        title_is_multiline = (tmp_line_index != title_contents_line_index);
        title_contents_line_index += line_index;
        line_index += tmp_line_index;
    } else {
        /* 제목을 읽기 전 위치로 돌아간다. */
        title_is_multiline = false;
        title_contents_beg = off;
        title_contents_end = off;
        title_contents_line_index = 0;
    }

    /* 정의의 마지막 줄에는 공백 외에 다른 내용이 올 수 없다. */
    if(off < lines[line_index].end)
        return false;

    if(label_is_multiline) {
        CHAR* label;
        SZ label_size;

        MD_CHECK(md_merge_lines_alloc(ctx, label_contents_beg, label_contents_end,
                    lines + label_contents_line_index, n_lines - label_contents_line_index,
                    _T(' '), &label, &label_size));
        def = (MD_REF_DEF*) md_add_label_def(ctx, &ctx->ref_def_hashtable, label, label_size);
        if(def == NULL) {
            ret = -1;
            free(label);
            goto abort;
        }
        def->label_needs_free = true;
    } else {
        def = (MD_REF_DEF*) md_add_label_def(ctx, &ctx->ref_def_hashtable,
                    STR(label_contents_beg), label_contents_end - label_contents_beg);
        if(def == NULL) {
            ret = -1;
            goto abort;
        }
    }

    if(title_is_multiline) {
        MD_CHECK(md_merge_lines_alloc(ctx, title_contents_beg, title_contents_end,
                    lines + title_contents_line_index, n_lines - title_contents_line_index,
                    _T('\n'), &def->title, &def->title_size));
        def->title_needs_free = true;
    } else {
        def->title = (CHAR*) STR(title_contents_beg);
        def->title_size = title_contents_end - title_contents_beg;
    }

    def->dest_beg = dest_contents_beg;
    def->dest_end = dest_contents_end;

    /* 정의로 소비한 줄 수를 알려 본문에서 제외한다. */
    return line_index + 1;

abort:
    /* def가 만들어졌다면 레이블과 제목은 테이블 소유이므로 md_free_ref_defs()에서
     * 정리한다. 등록 전 실패한 경우에만 여기서 해제한다. */
    return ret;
}

/* 인라인 레이블을 정의와 연결한다. 여러 줄짜리 레이블만 임시로 합치고 제목은 정의가 가진
 * 문자열을 빌려 쓴다. */
static int
md_is_link_reference(MD_CTX* ctx, const MD_LINE* lines, MD_SIZE n_lines,
                     OFF beg, OFF end, MD_LINK_ATTR* attr)
{
    const MD_REF_DEF* def;
    const MD_LINE* beg_line;
    int is_multiline;
    CHAR* label;
    SZ label_size;
    int ret = false;

    MD_ASSERT(CH(beg) == _T('[') || CH(beg) == _T('!'));
    MD_ASSERT(CH(end-1) == _T(']'));

    if(ctx->max_ref_def_output == 0)
        return false;

    beg += (CH(beg) == _T('!') ? 2 : 1);
    end--;

    /* 시작 위치와 끝 위치가 각각 어느 줄에 속하는지 찾는다. */
    beg_line = md_lookup_line(beg, lines, n_lines, NULL);
    is_multiline = (end > beg_line->end);

    if(is_multiline) {
        MD_CHECK(md_merge_lines_alloc(ctx, beg, end, beg_line,
                 (int)(n_lines - (beg_line - lines)), _T(' '), &label, &label_size));
    } else {
        label = (CHAR*) STR(beg);
        label_size = end - beg;
    }

    def = md_lookup_ref_def(ctx, label, label_size);
    if(def != NULL) {
        attr->dest_beg = def->dest_beg;
        attr->dest_end = def->dest_end;
        attr->title = def->title;
        attr->title_size = def->title_size;
        attr->title_needs_free = false;
    }

    if(is_multiline)
        free(label);

    if(def != NULL) {
        /* 같은 정의를 여러 번 펼쳐도 출력량이 과도하게 늘지 않도록 예상 크기를 차감한다.
         * https://github.com/mity/md4c/issues/238 참고. */
        MD_SIZE output_size_estimation = def->entry.label_size + def->title_size + def->dest_end - def->dest_beg;
        if(output_size_estimation < ctx->max_ref_def_output) {
            ctx->max_ref_def_output -= output_size_estimation;
            ret = true;
        } else {
            MD_LOG("Too many link reference definition instantiations.");
            ctx->max_ref_def_output = 0;
        }
    }

abort:
    return ret;
}

/* 링크 텍스트 뒤의 '(주소 "제목")' 부분을 읽는다. 마지막 괄호까지 확인해야 인라인 링크가
 * 된다. */
static int
md_is_inline_link_spec(MD_CTX* ctx, const MD_LINE* lines, MD_SIZE n_lines,
                       OFF beg, OFF* p_end, MD_LINK_ATTR* attr)
{
    MD_SIZE line_index = 0;
    MD_SIZE tmp_line_index;
    OFF title_contents_beg;
    OFF title_contents_end;
    MD_SIZE title_contents_line_index;
    int title_is_multiline;
    OFF off = beg;
    int ret = false;

    md_lookup_line(off, lines, n_lines, &line_index);

    MD_ASSERT(CH(off) == _T('('));
    off++;

    /* 주소 앞의 공백에는 줄바꿈이 한 번까지 올 수 있다. */
    while(off < lines[line_index].end  &&  ISWHITESPACE(off))
        off++;
    if(off >= lines[line_index].end  &&  (off >= ctx->size  ||  ISNEWLINE(off))) {
        line_index++;
        if(line_index >= n_lines)
            return false;
        off = lines[line_index].beg;
    }

    /* 제목도 없을 때만 목적지를 생략할 수 있다. */
    if(off < ctx->size  &&  CH(off) == _T(')')) {
        attr->dest_beg = off;
        attr->dest_end = off;
        attr->title = NULL;
        attr->title_size = 0;
        attr->title_needs_free = false;
        off++;
        *p_end = off;
        return true;
    }

    /* 목적지의 시작과 끝을 구한다. */
    if(!md_is_link_destination(ctx, off, lines[line_index].end,
                        &off, &attr->dest_beg, &attr->dest_end))
        return false;

    /* 주소 뒤에 제목이 있는지 시도한다. */
    if(md_is_link_title(ctx, lines + line_index, n_lines - line_index, off,
                &off, &title_contents_line_index, &tmp_line_index,
                &title_contents_beg, &title_contents_end))
    {
        title_is_multiline = (tmp_line_index != title_contents_line_index);
        title_contents_line_index += line_index;
        line_index += tmp_line_index;
    } else {
        /* 제목이 없으면 주소를 읽은 위치로 되돌린다. */
        title_is_multiline = false;
        title_contents_beg = off;
        title_contents_end = off;
        title_contents_line_index = 0;
    }

    /* 남은 공백을 지나 닫는 괄호까지 확인한다. */
    while(off < lines[line_index].end  &&  ISWHITESPACE(off))
        off++;
    if(off >= lines[line_index].end) {
        line_index++;
        if(line_index >= n_lines)
            return false;
        off = lines[line_index].beg;
    }
    if(CH(off) != _T(')'))
        goto abort;
    off++;

    if(title_contents_beg >= title_contents_end) {
        attr->title = NULL;
        attr->title_size = 0;
        attr->title_needs_free = false;
    } else if(!title_is_multiline) {
        attr->title = (CHAR*) STR(title_contents_beg);
        attr->title_size = title_contents_end - title_contents_beg;
        attr->title_needs_free = false;
    } else {
        MD_CHECK(md_merge_lines_alloc(ctx, title_contents_beg, title_contents_end,
                    lines + title_contents_line_index, n_lines - title_contents_line_index,
                    _T('\n'), &attr->title, &attr->title_size));
        attr->title_needs_free = true;
    }

    *p_end = off;
    ret = true;

abort:
    return ret;
}

/* 여러 줄을 합치느라 할당한 레이블과 제목만 해제하고 정의 테이블을 비운다. */
static void
md_free_ref_defs(MD_CTX* ctx)
{
    unsigned i;

    md_free_label_hashtable(ctx, &ctx->ref_def_hashtable);

    for(i = 0; i < ctx->ref_def_hashtable.n_defs; i++) {
        MD_REF_DEF* def = &ctx->ref_def_hashtable.ref_defs[i];

        if(def->label_needs_free)
            free((void*) def->entry.label);
        if(def->title_needs_free)
            free(def->title);
    }

    free(ctx->ref_def_hashtable.ref_defs);
}


/************************************
 *** 인라인 요소 분석과 콜백 전달 ***
 ************************************/

/* 한 블록의 본문을 세 단계로 처리한다. 예를 들어 코드 안의 별표는 강조를 열지 않는다.
 * 1. md_collect_marks()가 구문에 쓰일 만한 위치를 ctx->marks에 모은다. 주변 문자만으로
 * 열기와 닫기 후보를 가려 두면 이후에는 원문 전체를 매번 훑지 않아도 된다.
 * 2. 구문별 분석 함수에서 우선순위가 높은 구문부터 확정한다. 엔티티처럼 단독으로 끝나는
 * 것은 바로 표시한다. 범위가 있는 기호는 앞의 짝을 먼저 찾고, 닫지 못하면 다음 짝을 위해
 * 여는 후보로 쌓는다. 이미 확정한 구간은 건너뛴다.
 * 3. 원문 순서대로 일반 텍스트를 text()에 넘기고, 확정된 경계에서 enter_span()과
 * leave_span()을 호출한다. */


/* 마크(MD_MARK)는 문법상 의미가 있을 수 있는 위치만 기록한다. 많이 생성되므로 한 캐시
 * 줄에 여러 개가 들어가도록 작게 유지한다.
 * 역슬래시와 NUL은 별도로 처리한다. '*', '_'는 강조, 백틱은 코드의 후보이고 '~', '+',
 * '='는 확장 옵션에 따라 취소선, 삽입, 하이라이트가 된다.
 * '&'와 세미콜론은 엔티티, '<'와 '>'는 HTML 또는 자동 링크의 경계다. '[', '!', ']'는
 * 링크와 이미지에, '@', ':', '.'은 꺾쇠괄호 없는 자동 링크에 쓰인다.
 * 'D'는 원문에 없는 더미 칸이다. 앞 기호를 둘로 나누거나 링크의 부가 정보를 보관할 여유
 * 공간으로 쓴다. */
struct MD_MARK_tag {
    union {
        struct {
            OFF beg;
            OFF end;
        };
        void* pointer; /* 더미 칸에는 포인터도 저장할 수 있다. */
    };

    /* 짝을 찾기 전에는 next로 여는 후보를 연결한다. 짝이 확정되면 여는 쪽의 next는 닫는
     * 쪽을, 닫는 쪽의 prev는 여는 쪽을 가리킨다. 둘 다 배열 인덱스다. */
    int prev;
    int next;
    CHAR ch;
    unsigned char flags;
};

/* 모든 마크에 공통으로 쓰는 상태 비트 */
#define MD_MARK_POTENTIAL_OPENER            0x01  /* 열기 후보 */
#define MD_MARK_POTENTIAL_CLOSER            0x02  /* 닫기 후보 */
#define MD_MARK_OPENER                      0x04  /* 열기로 확정 */
#define MD_MARK_CLOSER                      0x08  /* 닫기로 확정 */
#define MD_MARK_RESOLVED                    0x10  /* 해석 완료 */

/* 기호별 상태 비트다. 서로 다른 종류에는 같은 비트 값을 재사용한다. */
#define MD_MARK_EMPH_OC                     0x20  /* 강조의 3의 배수 규칙에 쓰는 양방향 후보 */
#define MD_MARK_EMPH_MOD3_0                 0x40
#define MD_MARK_EMPH_MOD3_1                 0x80
#define MD_MARK_EMPH_MOD3_2                 (0x40 | 0x80)
#define MD_MARK_EMPH_MOD3_MASK              (0x40 | 0x80)
#define MD_MARK_AUTOLINK                    0x20  /* '<'와 '>'의 용도 구별 */
#define MD_MARK_AUTOLINK_MISSING_MAILTO     0x40  /* '@' 앞에 mailto:가 필요함 */
#define MD_MARK_VALIDPERMISSIVEAUTOLINK     0x20  /* '@', ':', '.'에서 찾은 자동 링크 */
#define MD_MARK_BRACKET_CANBEIMAGE          0x20  /* '[' 앞의 '!'까지 이미지로 포함 가능 */
#define MD_MARK_BRACKET_HASNESTED           0x40  /* 중첩된 '['가 있어 레이블 후보에서 제외 */
#define MD_MARK_BRACKET_FOOTNOTEREF         0x80  /* 일반 링크와 각주 참조를 구분 */
#define MD_MARK_DUMMY_BRACKET_CONSUMED      0x20  /* '[' 뒤의 더미에 짝을 찾았다고 표시 */

/* 강조 기호의 종류, 양방향 여부, 길이를 3으로 나눈 나머지에 따라 후보 스택을 고른다. */
static MD_MARKSTACK*
md_emph_stack(MD_CTX* ctx, MD_CHAR ch, unsigned flags)
{
    MD_MARKSTACK* stack;

    switch(ch) {
        case '*':   stack = &ASTERISK_OPENERS_oo_mod3_0; break;
        case '_':   stack = &UNDERSCORE_OPENERS_oo_mod3_0; break;
        default:    MD_UNREACHABLE();
    }

    if(flags & MD_MARK_EMPH_OC)
        stack += 3;

    switch(flags & MD_MARK_EMPH_MOD3_MASK) {
        case MD_MARK_EMPH_MOD3_0:   stack += 0; break;
        case MD_MARK_EMPH_MOD3_1:   stack += 1; break;
        case MD_MARK_EMPH_MOD3_2:   stack += 2; break;
        default:                    MD_UNREACHABLE();
    }

    return stack;
}

/* 기호에 맞는 스택을 선택한다. 강조는 길이 규칙이 있어 별도로 분류한다. */
static MD_MARKSTACK*
md_opener_stack(MD_CTX* ctx, int mark_index)
{
    MD_MARK* mark = &ctx->marks[mark_index];

    switch(mark->ch) {
        case _T('*'):
        case _T('_'):   return md_emph_stack(ctx, mark->ch, mark->flags);

        case _T('~'):   return (mark->end - mark->beg == 1) ? &TILDE_OPENERS_1 : &TILDE_OPENERS_2;

        case _T('^'):   return &CARET_OPENERS;
        case _T('|'):   return &PIPE_OPENERS;
        case _T('='):   return &EQUAL_OPENERS;
        case _T('+'):   return &PLUS_OPENERS;

        default:        MD_UNREACHABLE();
    }
}

/* 마크 배열을 필요에 따라 늘리고 원문 구간과 후보 상태를 함께 기록한다. */
static MD_MARK*
md_add_mark(MD_CTX* ctx)
{
    if(ctx->n_marks >= ctx->alloc_marks) {
        MD_MARK* new_marks;

        ctx->alloc_marks = (ctx->alloc_marks > 0
                ? ctx->alloc_marks + ctx->alloc_marks / 2
                : 64);
        new_marks = realloc(ctx->marks, ctx->alloc_marks * sizeof(MD_MARK));
        if(new_marks == NULL) {
            MD_LOG("realloc() failed.");
            return NULL;
        }

        ctx->marks = new_marks;
    }

    return &ctx->marks[ctx->n_marks++];
}

#define ADD_MARK_()                                                     \
        do {                                                            \
            mark = md_add_mark(ctx);                                    \
            if(mark == NULL) {                                          \
                ret = -1;                                               \
                goto abort;                                             \
            }                                                           \
        } while(0)

#define ADD_MARK(ch_, beg_, end_, flags_)                               \
        do {                                                            \
            ADD_MARK_();                                                \
            mark->beg = (beg_);                                         \
            mark->end = (end_);                                         \
            mark->prev = -1;                                            \
            mark->next = -1;                                            \
            mark->ch = (char)(ch_);                                     \
            mark->flags = (flags_);                                     \
        } while(0)


/* 기존 맨 위 항목을 next에 연결한 뒤 새 후보를 맨 위에 둔다. */
static inline void
md_mark_stack_push(MD_CTX* ctx, MD_MARKSTACK* stack, int mark_index)
{
    ctx->marks[mark_index].next = stack->top;
    stack->top = mark_index;
}

/* 맨 위 후보를 꺼내고 그 아래 후보를 새 맨 위로 삼는다. */
static inline int
md_mark_stack_pop(MD_CTX* ctx, MD_MARKSTACK* stack)
{
    int top = stack->top;
    if(top >= 0)
        stack->top = ctx->marks[top].next;
    return top;
}

/* 더미 마크에만 위치 정보 대신 포인터를 저장할 수 있다. */
static inline void
md_mark_store_ptr(MD_CTX* ctx, int mark_index, void* ptr)
{
    MD_ASSERT(ctx->marks[mark_index].ch == 'D');
    ctx->marks[mark_index].pointer = ptr;
}

/* 더미에 보관해 두었던 부가 정보의 주소를 꺼낸다. */
static inline void*
md_mark_get_ptr(MD_CTX* ctx, int mark_index)
{
    MD_ASSERT(ctx->marks[mark_index].ch == 'D');
    return ctx->marks[mark_index].pointer;
}

/* 두 마크를 하나의 인라인 구간으로 확정한다. */
static inline void
md_resolve_range(MD_CTX* ctx, int opener_index, int closer_index)
{
    MD_MARK* opener = &ctx->marks[opener_index];
    MD_MARK* closer = &ctx->marks[closer_index];

    /* 양쪽에서 상대편을 바로 찾도록 연결하고 해석이 끝났다고 표시한다. */
    opener->next = closer_index;
    closer->prev = opener_index;

    opener->flags |= MD_MARK_OPENER | MD_MARK_RESOLVED;
    closer->flags |= MD_MARK_CLOSER | MD_MARK_RESOLVED;
}

/* 두 구간이 엇갈리지 않게 모든 스택에서 지정한 위치 이후의 열기 후보를 꺼낸다. */
static void
md_pop_openers(MD_CTX* ctx, int opener_index)
{
    int i;

    for(i = 0; i < (int) SIZEOF_ARRAY(ctx->opener_stacks); i++) {
        MD_MARKSTACK* stack = &ctx->opener_stacks[i];
        while(stack->top >= opener_index)
            md_mark_stack_pop(ctx, stack);
    }
}

/* 더 이상 해석하면 안 되는 범위의 마크를 더미로 바꾼다. 배열을 옮기지 않아 다른 인덱스는
 * 유효하다. */
static void
md_disable_marks(MD_CTX* ctx, int mark_index0, int mark_index1)
{
    int i;

    for(i = mark_index0; i < mark_index1; i++) {
        MD_MARK* mark = &ctx->marks[i];

        mark->ch = 'D';
        mark->flags = 0;
    }
}

/* 활성화한 문법에 필요한 문자만 표에 표시해 평범한 본문을 빠르게 건너뛴다. */
static void
md_build_mark_char_map(MD_CTX* ctx)
{
    memset(ctx->mark_char_map, 0, sizeof(ctx->mark_char_map));

    ctx->mark_char_map['\\'] = 1;
    ctx->mark_char_map['*'] = 1;
    ctx->mark_char_map['_'] = 1;
    ctx->mark_char_map['`'] = 1;
    ctx->mark_char_map['&'] = 1;
    ctx->mark_char_map[';'] = 1;
    ctx->mark_char_map['<'] = 1;
    ctx->mark_char_map['>'] = 1;
    ctx->mark_char_map['['] = 1;
    ctx->mark_char_map['!'] = 1;
    ctx->mark_char_map[']'] = 1;
    ctx->mark_char_map['\0'] = 1;

    if(ctx->parser.flags & (MD_FLAG_STRIKETHROUGH | MD_FLAG_SUBSCRIPTS))
        ctx->mark_char_map['~'] = 1;

    if(ctx->parser.flags & MD_FLAG_SUPERSCRIPTS)
        ctx->mark_char_map['^'] = 1;

    if(ctx->parser.flags & MD_FLAG_LATEXMATHSPANS)
        ctx->mark_char_map['$'] = 1;

    if(ctx->parser.flags & MD_FLAG_HIGHLIGHT)
        ctx->mark_char_map['='] = 1;

    if(ctx->parser.flags & MD_FLAG_INSERT)
        ctx->mark_char_map['+'] = 1;

    if(ctx->parser.flags & MD_FLAG_PERMISSIVEEMAILAUTOLINKS)
        ctx->mark_char_map['@'] = 1;

    if(ctx->parser.flags & MD_FLAG_PERMISSIVEURLAUTOLINKS)
        ctx->mark_char_map[':'] = 1;

    if(ctx->parser.flags & MD_FLAG_PERMISSIVEWWWAUTOLINKS)
        ctx->mark_char_map['.'] = 1;

    if((ctx->parser.flags & MD_FLAG_TABLES) || (ctx->parser.flags & MD_FLAG_WIKILINKS) ||
       (ctx->parser.flags & MD_FLAG_SPOILERS))
        ctx->mark_char_map['|'] = 1;

    if(ctx->parser.flags & MD_FLAG_COLLAPSEWHITESPACE) {
        int i;

        for(i = 0; i < (int) sizeof(ctx->mark_char_map); i++) {
            if(ISWHITESPACE_(i))
                ctx->mark_char_map[i] = 1;
        }
    }
}

/* 여는 백틱 묶음과 길이가 정확히 같은 닫는 묶음을 찾아 인라인 코드의 범위를 정한다. */
static int
md_is_code_span(MD_CTX* ctx, const MD_LINE* lines, MD_SIZE n_lines, OFF beg,
                MD_MARK* opener, MD_MARK* closer,
                OFF last_potential_closers[CODESPAN_MARK_MAXLEN],
                int* p_reached_paragraph_end)
{
    OFF opener_beg = beg;
    OFF opener_end;
    OFF closer_beg;
    OFF closer_end;
    SZ mark_len;
    OFF line_end;
    int has_space_after_opener = false;
    int has_eol_after_opener = false;
    int has_space_before_closer = false;
    int has_eol_before_closer = false;
    int has_only_space = true;
    MD_SIZE line_index = 0;

    line_end = lines[0].end;
    opener_end = opener_beg;
    while(opener_end < line_end  &&  CH(opener_end) == _T('`'))
        opener_end++;
    has_space_after_opener = (opener_end < line_end && CH(opener_end) == _T(' '));
    has_eol_after_opener = (opener_end == line_end);

    /* 짝을 찾지 못해도 호출자가 여는 백틱 묶음 전체를 건너뛸 수 있어야 한다. */
    opener->end = opener_end;

    mark_len = opener_end - opener_beg;
    if(mark_len > CODESPAN_MARK_MAXLEN)
        return false;

    /* 이 길이의 닫는 묶음이 없음을 이미 확인했다면 다시 찾지 않는다. 이슈 #59 참고. */
    if(last_potential_closers[mark_len-1] >= lines[n_lines-1].end  ||
       (*p_reached_paragraph_end  &&  last_potential_closers[mark_len-1] < opener_end))
        return false;

    closer_beg = opener_end;

    /* 길이가 같은 닫는 백틱 묶음을 찾는다. */
    while(true) {
        while(closer_beg < line_end  &&  CH(closer_beg) != _T('`')) {
            if(CH(closer_beg) != _T(' '))
                has_only_space = false;
            closer_beg++;
        }
        closer_end = closer_beg;
        while(closer_end < line_end  &&  CH(closer_end) == _T('`'))
            closer_end++;

        if(closer_end - closer_beg == mark_len) {
            /* 짝이 맞으므로 닫는 묶음 뒤까지 소비한다. */
            has_space_before_closer = (closer_beg > lines[line_index].beg && CH(closer_beg-1) == _T(' '));
            has_eol_before_closer = (closer_beg == lines[line_index].beg);
            break;
        }

        if(closer_end - closer_beg > 0) {
            /* 현재 여는 묶음과 길이가 다른 백틱을 발견했다. */
            has_only_space = false;

            /* 이번 탐색에 실패해도 다른 길이의 후보를 다시 검색하지 않도록 위치를
             * 기억한다. */
            if(closer_end - closer_beg < CODESPAN_MARK_MAXLEN) {
                if(closer_beg > last_potential_closers[closer_end - closer_beg - 1])
                    last_potential_closers[closer_end - closer_beg - 1] = closer_beg;
            }
        }

        if(closer_end >= line_end) {
            line_index++;
            if(line_index >= n_lines) {
                /* 문단 끝까지 같은 길이의 묶음이 없다. */
                *p_reached_paragraph_end = true;
                return false;
            }
            /* 다음 줄에서도 찾는다. */
            line_end = lines[line_index].end;
            closer_beg = lines[line_index].beg;
        } else {
            closer_beg = closer_end;
        }
    }

    /* 코드 양 끝이 공백이나 줄바꿈이고 전체가 공백뿐인 경우가 아니라면 양쪽에서 한 칸씩
     * 뺀다. */
    if(!has_only_space  &&
       (has_space_after_opener || has_eol_after_opener)  &&
       (has_space_before_closer || has_eol_before_closer))
    {
        if(has_space_after_opener)
            opener_end++;
        else
            opener_end = lines[1].beg;

        if(has_space_before_closer)
            closer_beg--;
        else {
            /* 이전 줄의 끝으로 돌아간다. */
            closer_beg = lines[line_index-1].end;
            /* 줄 분석에서 제외했던 끝 공백은 코드 내용에 포함한다. */
            while(closer_beg < ctx->size  &&  ISBLANK(closer_beg))
                closer_beg++;
        }
    }

    opener->ch = _T('`');
    opener->beg = opener_beg;
    opener->end = opener_end;
    opener->flags = MD_MARK_POTENTIAL_OPENER;
    closer->ch = _T('`');
    closer->beg = closer_beg;
    closer->end = closer_end;
    closer->flags = MD_MARK_POTENTIAL_CLOSER;
    return true;
}

/* 꺾쇠괄호 사이의 주소가 URI 자동 링크 규칙을 따르는지 확인한다. */
static int
md_is_autolink_uri(MD_CTX* ctx, OFF beg, OFF max_end, OFF* p_end)
{
    OFF off = beg+1;

    MD_ASSERT(CH(beg) == _T('<'));

    /* 콜론 앞의 스킴 이름과 길이를 검사한다. */
    if(off >= max_end  ||  !ISALNUM(off))
        return false;
    off++;
    while(1) {
        if(off >= max_end)
            return false;
        if(off - beg > 32)
            return false;
        if(CH(off) == _T(':')  &&  off - beg >= 3)
            break;
        if(!ISALNUM(off) && CH(off) != _T('+') && CH(off) != _T('-') && CH(off) != _T('.'))
            return false;
        off++;
    }

    /* 스킴 뒤에서 주소에 허용되지 않는 문자를 검사한다. */
    while(off < max_end  &&  CH(off) != _T('>')) {
        if(ISCNTRLORWHITESPACE(off)  ||  CH(off) == _T('<'))
            return false;
        off++;
    }

    if(off >= max_end)
        return false;

    MD_ASSERT(CH(off) == _T('>'));
    *p_end = off+1;
    return true;
}

/* 꺾쇠괄호 안의 이메일 주소를 사용자 이름과 도메인으로 나눠 검사한다. */
static int
md_is_autolink_email(MD_CTX* ctx, OFF beg, OFF max_end, OFF* p_end)
{
    OFF off = beg + 1;
    int label_len;

    MD_ASSERT(CH(beg) == _T('<'));

    /* 사용자 이름, '@', 점으로 구분된 도메인 이름을 순서대로 읽는다. */

    /* '@' 앞에 허용된 문자가 한 개 이상 있어야 한다. */
    while(off < max_end  &&  (ISALNUM(off) || ISANYOF(off, _T(".!#$%&'*+/=?^_`{|}~-"))))
        off++;
    if(off <= beg+1)
        return false;

    /* 두 부분의 경계는 '@'다. */
    if(off >= max_end  ||  CH(off) != _T('@'))
        return false;
    off++;

    /* 점으로 나뉜 각 부분은 영숫자와 하이픈 1~63자로 구성한다. 양 끝에는 하이픈이 올 수
     * 없다. */
    label_len = 0;
    while(off < max_end) {
        if(ISALNUM(off) || (CH(off) == _T('-')  &&  label_len > 0))
            label_len++;
        else if(CH(off) == _T('.')  &&  label_len > 0  &&  CH(off-1) != _T('-'))
            label_len = 0;
        else
            break;

        if(label_len > 63)
            return false;

        off++;
    }

    if(label_len <= 0  || off >= max_end  ||  CH(off) != _T('>') ||  CH(off-1) == _T('-'))
        return false;

    *p_end = off+1;
    return true;
}

/* URI와 이메일을 구별해 렌더링할 때 mailto:가 필요한지 알려 준다. */
static int
md_is_autolink(MD_CTX* ctx, OFF beg, OFF max_end, OFF* p_end, int* p_missing_mailto)
{
    if(md_is_autolink_uri(ctx, beg, max_end, p_end)) {
        *p_missing_mailto = false;
        return true;
    }

    if(md_is_autolink_email(ctx, beg, max_end, p_end)) {
        *p_missing_mailto = true;
        return true;
    }

    return false;
}

/* 블록의 각 줄을 한 번씩 훑어 마크를 모은다. 코드와 HTML처럼 내부를 다시 해석하면 안
 * 되는 범위는 여기서 확정한다. */
static int
md_collect_marks(MD_CTX* ctx, const MD_LINE* lines, MD_SIZE n_lines, int table_mode)
{
    MD_SIZE line_index;
    int ret = 0;
    MD_MARK* mark;
    OFF codespan_last_potential_closers[CODESPAN_MARK_MAXLEN] = { 0 };
    int codespan_scanned_till_paragraph_end = false;

    for(line_index = 0; line_index < n_lines; line_index++) {
        const MD_LINE* line = &lines[line_index];
        OFF off = line->beg;

        while(true) {
            CHAR ch;

#ifdef MD4C_USE_UTF16
    /* UTF-16에서는 ASCII 범위만 표에 들어간다. */
    #define IS_MARK_CHAR(off)   ((CH(off) < SIZEOF_ARRAY(ctx->mark_char_map))  &&  \
                                (ctx->mark_char_map[(unsigned char) CH(off)]))
#else
    /* 8비트 인코딩에서는 모든 바이트 값을 표에서 바로 찾을 수 있다. */
    #define IS_MARK_CHAR(off)   (ctx->mark_char_map[(unsigned char) CH(off)])
#endif

            /* 평범한 문자를 여러 개씩 검사해 반복문의 분기 횟수를 줄인다. */
            while(off + 3 < line->end  &&  !IS_MARK_CHAR(off+0)  &&  !IS_MARK_CHAR(off+1)
                                       &&  !IS_MARK_CHAR(off+2)  &&  !IS_MARK_CHAR(off+3))
                off += 4;
            while(off < line->end  &&  !IS_MARK_CHAR(off+0))
                off++;

            if(off >= line->end)
                break;

            ch = CH(off);

            /* 역슬래시 뒤의 줄바꿈은 강제 줄바꿈이므로 줄 끝 너머도 확인한다. */
            if(ch == _T('\\')  &&  off+1 < ctx->size  &&  (ISPUNCT(off+1) || ISNEWLINE(off+1))) {
                /* 블록 마지막 줄 뒤에는 강제 줄바꿈을 만들지 않는다. */
                if(!ISNEWLINE(off+1)  ||  line_index+1 < n_lines)
                    ADD_MARK(ch, off, off+2, MD_MARK_RESOLVED);
                off += 2;
                continue;
            }

            /* 별표와 밑줄은 주변 문자를 보고 강조를 열거나 닫을 수 있는지 판단한다. */
            if(ch == _T('*')  ||  ch == _T('_')) {
                OFF tmp = off+1;
                int left_level;     /* 왼쪽 문자 분류. 공백 0, 문장 부호 1, 그 밖은 2 */
                int right_level;    /* 오른쪽도 같은 기준으로 분류한다. */

                while(tmp < line->end  &&  CH(tmp) == ch)
                    tmp++;

                if(off == line->beg  ||  ISUNICODEWHITESPACEBEFORE(off))
                    left_level = 0;
                else if(ISUNICODEPUNCTBEFORE(off))
                    left_level = 1;
                else
                    left_level = 2;

                if(tmp == line->end  ||  ISUNICODEWHITESPACE(tmp))
                    right_level = 0;
                else if(ISUNICODEPUNCT(tmp))
                    right_level = 1;
                else
                    right_level = 2;

                /* 단어 안의 밑줄은 본문으로 남긴다. */
                if(ch == _T('_')  &&  left_level == 2  &&  right_level == 2) {
                    left_level = 0;
                    right_level = 0;
                }

                if(left_level != 0  ||  right_level != 0) {
                    unsigned flags = 0;

                    if(left_level > 0  &&  left_level >= right_level)
                        flags |= MD_MARK_POTENTIAL_CLOSER;
                    if(right_level > 0  &&  right_level >= left_level)
                        flags |= MD_MARK_POTENTIAL_OPENER;
                    if(flags == (MD_MARK_POTENTIAL_OPENER | MD_MARK_POTENTIAL_CLOSER))
                        flags |= MD_MARK_EMPH_OC;

                    /* 묶음을 나눠도 강조의 3의 배수 규칙은 처음 길이에 적용한다. 미리
                     * 3으로 나눈 나머지를 저장한다. */
                    switch((tmp - off) % 3) {
                        case 0: flags |= MD_MARK_EMPH_MOD3_0; break;
                        case 1: flags |= MD_MARK_EMPH_MOD3_1; break;
                        case 2: flags |= MD_MARK_EMPH_MOD3_2; break;
                    }

                    ADD_MARK(ch, off, tmp, flags);

                    /* '**foo* bar*'의 첫 별표 두 개는 서로 다른 위치에서 닫힌다. 나중에
                     * 묶음을 나눌 수 있도록 뒤에 더미 칸을 남긴다. */
                    off++;
                    while(off < tmp) {
                        ADD_MARK('D', off, off, 0);
                        off++;
                    }
                    continue;
                }

                off = tmp;
                continue;
            }

            /* 백틱 묶음과 짝을 이루는 코드 경계를 찾는다. */
            if(ch == _T('`')) {
                MD_MARK opener;
                MD_MARK closer;
                int is_code_span;

                is_code_span = md_is_code_span(ctx, line, n_lines - line_index, off,
                            &opener, &closer, codespan_last_potential_closers,
                            &codespan_scanned_till_paragraph_end);
                if(is_code_span) {
                    ADD_MARK(opener.ch, opener.beg, opener.end, opener.flags);
                    ADD_MARK(closer.ch, closer.beg, closer.end, closer.flags);
                    md_resolve_range(ctx, ctx->n_marks-2, ctx->n_marks-1);
                    off = closer.end;

                    /* 코드가 여러 줄이면 현재 줄도 그 끝까지 옮긴다. */
                    if(off > line->end)
                        line = md_lookup_line(off, lines, n_lines, &line_index);
                    continue;
                }

                off = opener.end;
                continue;
            }

            /* '&'는 엔티티의 시작 후보다. */
            if(ch == _T('&')) {
                ADD_MARK(ch, off, off+1, MD_MARK_POTENTIAL_OPENER);
                off++;
                continue;
            }

            /* 세미콜론은 엔티티의 끝 후보다. */
            if(ch == _T(';')) {
                /* 바로 앞 마크가 '&'가 아니면 엔티티를 닫을 수 없다. */
                if(ctx->n_marks > 0  &&  ctx->marks[ctx->n_marks-1].ch == _T('&'))
                    ADD_MARK(ch, off, off+1, MD_MARK_POTENTIAL_CLOSER);

                off++;
                continue;
            }

            /* '<'는 자동 링크나 HTML을 열 수 있다. */
            if(ch == _T('<')) {
                int is_autolink;
                OFF autolink_end;
                int missing_mailto;

                if(!(ctx->parser.flags & MD_FLAG_NOHTMLSPANS)) {
                    int is_html;
                    OFF html_end;

                    /* HTML 안의 백틱이나 대괄호가 다른 구문을 여는 일을 막으려면 마크를
                     * 수집하는 시점에 HTML을 먼저 인식해야 한다. */
                    is_html = md_is_html_any(ctx, line, n_lines - line_index, off,
                                    lines[n_lines-1].end, &html_end);
                    if(is_html) {
                        ADD_MARK(_T('<'), off, off, MD_MARK_OPENER | MD_MARK_RESOLVED);
                        ADD_MARK(_T('>'), html_end, html_end, MD_MARK_CLOSER | MD_MARK_RESOLVED);
                        ctx->marks[ctx->n_marks-2].next = ctx->n_marks-1;
                        ctx->marks[ctx->n_marks-1].prev = ctx->n_marks-2;
                        off = html_end;

                        /* HTML이 끝나는 줄까지 이동한다. */
                        if(off > line->end)
                            line = md_lookup_line(off, lines, n_lines, &line_index);
                        continue;
                    }
                }

                is_autolink = md_is_autolink(ctx, off, lines[n_lines-1].end,
                                    &autolink_end, &missing_mailto);
                if(is_autolink) {
                    unsigned flags = MD_MARK_RESOLVED | MD_MARK_AUTOLINK;
                    if(missing_mailto)
                        flags |= MD_MARK_AUTOLINK_MISSING_MAILTO;

                    ADD_MARK(_T('<'), off, off+1, MD_MARK_OPENER | flags);
                    ADD_MARK(_T('>'), autolink_end-1, autolink_end, MD_MARK_CLOSER | flags);
                    ctx->marks[ctx->n_marks-2].next = ctx->n_marks-1;
                    ctx->marks[ctx->n_marks-1].prev = ctx->n_marks-2;
                    off = autolink_end;
                    continue;
                }

                off++;
                continue;
            }

            /* 링크와 각주 등에 쓰일 대괄호를 기록한다. */
            if(ch == _T('[')  ||  (ch == _T('!') && off+1 < line->end && CH(off+1) == _T('['))) {
                if(ch == _T('!')) {
                    ADD_MARK(ch, off+1, off+2, MD_MARK_POTENTIAL_OPENER | MD_MARK_BRACKET_CANBEIMAGE);
                    off += 2;
                } else {
                    ADD_MARK(ch, off, off+1, MD_MARK_POTENTIAL_OPENER);
                    off += 1;
                }

                /* 링크로 확정될 때 목적지와 제목을 넣을 두 칸을 미리 확보한다. */
                ADD_MARK('D', off, off, 0);
                ADD_MARK('D', off, off, 0);
                continue;
            }
            if(ch == _T(']')) {
                ADD_MARK(ch, off, off+1, MD_MARK_POTENTIAL_CLOSER);
                off++;
                continue;
            }

            /* 꺾쇠괄호 없는 이메일에서 '@'를 기준으로 양쪽을 조사할 후보다. */
            if(ch == _T('@')) {
                if(line->beg + 1 <= off  &&  ISALNUM(off-1)  &&
                    off + 3 < line->end  &&  ISALNUM(off+1))
                {
                    ADD_MARK(ch, off, off+1, MD_MARK_POTENTIAL_OPENER);
                    /* 닫는 마크를 넣을 칸을 남긴다. */
                    ADD_MARK('D', line->beg, line->end, 0);
                }

                off++;
                continue;
            }

            /* 스킴 뒤의 콜론에서 자동 링크 후보를 찾는다. */
            if(ch == _T(':')) {
                static const struct {
                    const CHAR* scheme;
                    SZ scheme_size;
                    const CHAR* suffix;
                    SZ suffix_size;
                } scheme_map[] = {
                    /* 흔히 쓰이는 스킴부터 비교한다. */
                    { _T("http"), 4,    _T("//"), 2 },
                    { _T("https"), 5,   _T("//"), 2 },
                    { _T("ftp"), 3,     _T("//"), 2 }
                };
                int scheme_index;

                for(scheme_index = 0; scheme_index < (int) SIZEOF_ARRAY(scheme_map); scheme_index++) {
                    const CHAR* scheme = scheme_map[scheme_index].scheme;
                    const SZ scheme_size = scheme_map[scheme_index].scheme_size;
                    const CHAR* suffix = scheme_map[scheme_index].suffix;
                    const SZ suffix_size = scheme_map[scheme_index].suffix_size;

                    if(line->beg + scheme_size <= off  &&  md_ascii_eq(STR(off-scheme_size), scheme, scheme_size)  &&
                        off + 1 + suffix_size < line->end  &&  md_ascii_eq(STR(off+1), suffix, suffix_size))
                    {
                        ADD_MARK(ch, off-scheme_size, off+1+suffix_size, MD_MARK_POTENTIAL_OPENER);
                        /* 주소 끝을 찾은 뒤 닫는 마크로 쓸 자리다. */
                        ADD_MARK('D', line->beg, line->end, 0);
                        off += 1 + suffix_size;
                        break;
                    }
                }

                off++;
                continue;
            }

            /* 'www.'로 시작하는 주소인지 확인한다. */
            if(ch == _T('.')) {
                if(line->beg + 3 <= off  &&  md_ascii_eq(STR(off-3), _T("www"), 3)  &&
                   (off-3 == line->beg || ISUNICODEWHITESPACEBEFORE(off-3) || ISUNICODEPUNCTBEFORE(off-3)))
                {
                    ADD_MARK(ch, off-3, off+1, MD_MARK_POTENTIAL_OPENER);
                    /* 닫는 마크를 위한 더미 칸을 둔다. */
                    ADD_MARK('D', line->beg, line->end, 0);
                    off++;
                    continue;
                }

                off++;
                continue;
            }

            /* 연속된 세로줄은 마크 하나로 모은다. 표에서는 길이에 상관없이 셀을 나눌 수
             * 있다. 아직 쓰이지 않은 세로줄이 하나면 위키 링크 구분자, 두 개면 스포일러
             * 경계가 될 수 있다. */
            if(ch == _T('|')) {
                OFF tmp = off + 1;
                while(tmp < line->end  &&  CH(tmp) == ch)
                    tmp++;

                if(table_mode  ||
                   (tmp - off == 1 && (ctx->parser.flags & MD_FLAG_WIKILINKS))  ||
                   (tmp - off == 2 && (ctx->parser.flags & MD_FLAG_SPOILERS)))
                    ADD_MARK(ch, off, tmp, MD_MARK_POTENTIAL_OPENER | MD_MARK_POTENTIAL_CLOSER);
                off = tmp;
                continue;
            }

            /* 위 첨자, 하이라이트, 삽입 표시의 경계 후보다. */
            if(ISANYOF3_(ch, _T('='), _T('+'), _T('^'))) {
                OFF tmp = off + 1;

                while(tmp < line->end && CH(tmp) == ch)
                    tmp++;

                /* 위 첨자는 '^' 한 개, 하이라이트는 '=' 두 개, 삽입은 '+' 두 개일 때만
                 * 성립한다. */
                if((ISANYOF2_(ch, _T('='), _T('+')) && tmp - off == 2) ||
                  (ch == _T('^') && tmp - off == 1)) {
                    unsigned flags = MD_MARK_POTENTIAL_OPENER | MD_MARK_POTENTIAL_CLOSER;

                    /* 바로 뒤가 공백이면 열 수 없고 바로 앞이 공백이면 닫을 수 없다. */
                    if(tmp >= line->end  ||  ISUNICODEWHITESPACE(tmp))
                        flags &= ~MD_MARK_POTENTIAL_OPENER;
                    if(off == line->beg  ||  ISUNICODEWHITESPACEBEFORE(off))
                        flags &= ~MD_MARK_POTENTIAL_CLOSER;
                    if(flags != 0)
                        ADD_MARK(ch, off, tmp, flags);
                }

                off = tmp;
                continue;
            }

            /* 물결표는 취소선 또는 아래 첨자를 나타낼 수 있다. */
            if(ch == _T('~')) {
                OFF tmp = off + 1;

                while(tmp < line->end && CH(tmp) == ch)
                    tmp++;

                if(tmp - off == 1  &&  (ctx->parser.flags & MD_FLAG_SUBSCRIPTS)) {
                    /* 아래 첨자 안쪽의 첫 문자와 마지막 문자는 공백일 수 없다. */
                    unsigned flags = MD_MARK_POTENTIAL_OPENER | MD_MARK_POTENTIAL_CLOSER;

                    if(tmp >= line->end  ||  ISUNICODEWHITESPACE(tmp))
                        flags &= ~MD_MARK_POTENTIAL_OPENER;
                    if(off == line->beg  ||  ISUNICODEWHITESPACEBEFORE(off))
                        flags &= ~MD_MARK_POTENTIAL_CLOSER;
                    if(flags != 0)
                        ADD_MARK(ch, off, tmp, flags);
                } else if(tmp - off <= 2  &&  (ctx->parser.flags & MD_FLAG_STRIKETHROUGH)) {
                    /* 취소선은 GitHub 방식에 따라 양옆의 공백과 문장 부호를 검사한다. */
                    unsigned flags = MD_MARK_POTENTIAL_OPENER | MD_MARK_POTENTIAL_CLOSER;

                    if(off > line->beg  &&  !ISUNICODEWHITESPACEBEFORE(off)  &&  !ISUNICODEPUNCTBEFORE(off))
                        flags &= ~MD_MARK_POTENTIAL_OPENER;
                    if(tmp < line->end  &&  !ISUNICODEWHITESPACE(tmp)  &&  !ISUNICODEPUNCT(tmp))
                        flags &= ~MD_MARK_POTENTIAL_CLOSER;
                    if(flags != 0)
                        ADD_MARK(ch, off, tmp, flags);
                }

                off = tmp;
                continue;
            }

            /* 달러 기호는 수식의 경계 후보다. */
            if(ch == _T('$')) {
                OFF tmp = off + 1;

                while(tmp < line->end && CH(tmp) == ch)
                    tmp++;

                if(tmp - off <= 2) {
                    unsigned flags = MD_MARK_POTENTIAL_OPENER | MD_MARK_POTENTIAL_CLOSER;

                    if(off > line->beg  &&  !ISUNICODEWHITESPACEBEFORE(off)  &&  !ISUNICODEPUNCTBEFORE(off))
                        flags &= ~MD_MARK_POTENTIAL_OPENER;
                    if(tmp < line->end  &&  !ISUNICODEWHITESPACE(tmp)  &&  !ISUNICODEPUNCT(tmp))
                        flags &= ~MD_MARK_POTENTIAL_CLOSER;
                    if(flags != 0)
                        ADD_MARK(ch, off, tmp, flags);
                }

                off = tmp;
                continue;
            }

            /* 공백 축약 옵션에 따라 연속된 공백 등을 한 칸으로 바꾼다. */
            if(ISWHITESPACE_(ch)) {
                OFF tmp = off+1;

                while(tmp < line->end  &&  ISWHITESPACE(tmp))
                    tmp++;

                if(tmp - off > 1  ||  ch != _T(' '))
                    ADD_MARK(ch, off, tmp, MD_MARK_RESOLVED);

                off = tmp;
                continue;
            }

            /* NUL은 일반 텍스트와 따로 전달한다. */
            if(ch == _T('\0')) {
                ADD_MARK(ch, off, off+1, MD_MARK_RESOLVED);
                off++;
                continue;
            }

            off++;
        }
    }

    /* 마지막에 더미를 두어 md_process_inlines()가 블록 끝도 같은 방식으로 처리하게 한다. */
    ADD_MARK(127, ctx->size, ctx->size, MD_MARK_RESOLVED);

abort:
    return ret;
}

/* 대괄호의 짝과 중첩 관계만 먼저 기록한다. */
static void
md_analyze_bracket(MD_CTX* ctx, int mark_index)
{
    /* '[본문]' 뒤에 참조 레이블이 올 수도 있고 '(주소)'가 올 수도 있다. 지금은 짝만 찾고
     * 링크의 종류는 뒤에서 정한다. */

    MD_MARK* mark = &ctx->marks[mark_index];

    if(mark->flags & MD_MARK_POTENTIAL_OPENER) {
        if(BRACKET_OPENERS.top >= 0)
            ctx->marks[BRACKET_OPENERS.top].flags |= MD_MARK_BRACKET_HASNESTED;

        /* 주소 안의 대괄호가 무효가 되면 닫는 쪽의 짝을 다시 찾아야 하므로 바깥 후보로
         * 가는 연결을 남긴다. */
        ctx->marks[mark_index+1].next = BRACKET_OPENERS.top;
        md_mark_stack_push(ctx, &BRACKET_OPENERS, mark_index);
        return;
    }

    if(BRACKET_OPENERS.top >= 0) {
        int opener_index = md_mark_stack_pop(ctx, &BRACKET_OPENERS);
        MD_MARK* opener = &ctx->marks[opener_index];

        /* 두 괄호가 서로를 가리키게 한다. */
        opener->next = mark_index;
        mark->prev = opener_index;

        /* 여는 쪽이 바뀌어도 처리 순서가 유지되도록 닫는 쪽을 대기열에 넣는다. */
        if(ctx->unresolved_link_tail >= 0)
            ctx->marks[ctx->unresolved_link_tail].next = mark_index;
        else
            ctx->unresolved_link_head = mark_index;
        ctx->unresolved_link_tail = mark_index;
        mark->next = -1;
    }
}

/* 아직 사용 가능한 여는 대괄호를 찾는다. 지나온 경로를 줄여 다음 탐색에서 무효화된
 * 후보를 다시 거치지 않게 한다. */
static int
md_bracket_opener(MD_CTX* ctx, int opener_index)
{
    int index = opener_index;

    while(index >= 0  &&  (ctx->marks[index].ch == _T('D')  ||
                          (ctx->marks[index+1].flags & MD_MARK_DUMMY_BRACKET_CONSUMED)))
        index = ctx->marks[index+1].next;

    while(opener_index != index) {
        int parent = ctx->marks[opener_index+1].next;
        ctx->marks[opener_index+1].next = index;
        opener_index = parent;
    }

    return index;
}

/* 링크 내부를 분석하는 함수는 아래에서 정의한다. */
static void md_analyze_link_contents(MD_CTX* ctx, const MD_LINE* lines, MD_SIZE n_lines,
                                     int mark_beg, int mark_end);

/* '[[목적지]]'와 '[[목적지|표시할 글]]' 형태의 위키 링크를 판별한다. */
static int
md_resolve_bracket_wikilink(MD_CTX* ctx, const MD_LINE* lines, MD_SIZE n_lines,
                            int opener_index, int closer_index,
                            MD_MARK* opener, MD_MARK* closer,
                            MD_MARK* next_opener, MD_MARK* next_closer,
                            OFF* last_link_beg, OFF* last_link_end,
                            int* p_closer_index)
{
    MD_MARK* delim = NULL;
    int delim_index;
    OFF dest_beg, dest_end;
    OFF off;

    if(!(ctx->parser.flags & MD_FLAG_WIKILINKS))
        return false;

    if(opener->ch != _T('[')  ||  opener->end - opener->beg != 1  ||
       next_opener == NULL  ||  next_opener->ch != _T('[')  ||  next_opener->end - next_opener->beg != 1  ||
       next_closer == NULL  ||  next_closer->ch != _T(']')  ||  next_closer->end - next_closer->beg != 1)
        return false;

    /* 대괄호 두 쌍이 올바른 순서로 중첩됐는지 검사한다. */
    if(next_opener->beg != opener->beg - 1  ||  next_closer->beg != closer->beg + 1)
        return false;

    /* 목적지는 MD_CHAR 기준 최대 100칸이다. 세로줄이 없으면 안쪽 전체를 목적지와 표시
     * 텍스트로 함께 쓴다. */
    delim_index = opener_index + 1;
    while(delim_index < closer_index) {
        MD_MARK* m = &ctx->marks[delim_index];
        if(m->ch == _T('|')  &&  m->end - m->beg == 1  &&  !(m->flags & MD_MARK_RESOLVED)) {
            delim = m;
            break;
        }
        if(m->ch != _T('D')) {
            if(m->beg - opener->end > 100)
                break;
            if(m->ch != _T('D')  &&  (m->flags & MD_MARK_OPENER))
                delim_index = m->next;
        }
        delim_index++;
    }

    dest_beg = opener->end;
    dest_end = (delim != NULL) ? delim->beg : closer->beg;
    if(dest_end - dest_beg == 0 || dest_end - dest_beg > 100)
        return false;

    /* 목적지에는 줄바꿈이 올 수 없다. */
    for(off = dest_beg; off < dest_end; off++) {
        if(ISNEWLINE(off))
            return false;
    }

    md_pop_openers(ctx, opener_index);

    if(delim != NULL) {
        if(delim->end < closer->beg) {
            md_disable_marks(ctx, opener_index+1, delim_index);
            delim->flags |= MD_MARK_RESOLVED;
            opener->end = delim->beg;
        } else {
            /* '[[foo|]]'처럼 구분자 바로 뒤에서 링크가 닫힌다. */
            md_disable_marks(ctx, opener_index+1, closer_index);
            closer->beg = delim->beg;
        }
    }

    opener->beg = next_opener->beg;
    closer->end = next_closer->end;
    md_resolve_range(ctx, opener_index, closer_index);

    *last_link_beg = opener->beg;
    *last_link_end = closer->end;

    if(delim != NULL)
        md_analyze_link_contents(ctx, lines, n_lines, delim_index+1, closer_index);

    *p_closer_index = next_closer->next;
    return true;
}

/* 이 블록의 '[^이름]'을 미리 모아 둔 각주 정의와 연결한다. */
static int
md_resolve_bracket_footnote(MD_CTX* ctx, MD_MARK* opener, MD_MARK* closer,
                            OFF* last_link_beg, OFF* last_link_end,
                            int* p_closer_index)
{
    MD_MARK* index_mark;
    MD_FOOTNOTE_DEF* def;
    OFF label_beg, label_end;

    if(!(ctx->parser.flags & MD_FLAG_FOOTNOTES))
        return false;
    if(opener->ch != _T('[')  ||  opener->end >= ctx->size  ||  CH(opener->end) != _T('^'))
        return false;

    closer = &ctx->marks[opener->next];

    /* 일반 링크보다 엄격한 각주 레이블 조건을 적용한다. */
    label_beg = opener->end + 1;
    if(!md_is_footnote_label(ctx, label_beg, &label_end)  ||  label_end != closer->beg)
        return false;

    if(label_beg >= label_end)
        return false;   /* 빈 레이블은 제외한다. */

    def = md_lookup_footnote_def(ctx, STR(label_beg), label_end - label_beg);
    if(def == NULL)
        return false;

    /* 각주로 확정한 경우에만 '^'까지 여는 기호에 포함한다. */
    opener->end = label_beg;

    /* 정의가 나온 순서가 아니라 본문에서 처음 인용한 순서대로 번호를 준다. */
    if(def->index == 0) {
        def->index = ++ctx->next_footnote_index;
        if(ctx->footnote_order != NULL)
            ctx->footnote_order[def->index - 1] = def;
    }
    def->ref_count++;

    /* 여는 마크 다음 칸에 콜백으로 전달할 번호와 인용 정보를 보관한다. */
    index_mark = opener + 1;
    MD_ASSERT(index_mark->ch == _T('D'));
    index_mark->beg = def->index;
    index_mark->end = def->ref_count;

    /* 이 대괄호 쌍을 다른 구문으로 해석하지 않도록 확정한다. */
    opener->flags |= MD_MARK_OPENER | MD_MARK_RESOLVED | MD_MARK_BRACKET_FOOTNOTEREF;
    closer->flags |= MD_MARK_CLOSER | MD_MARK_RESOLVED | MD_MARK_BRACKET_FOOTNOTEREF;
    *last_link_beg = opener->beg;
    *last_link_end = closer->end;

    *p_closer_index = closer->next;
    return true;
}

/* 대괄호 쌍이 CommonMark 링크나 이미지인지 검사한다. 오류가 나면 -1, 그 밖에는 0을
 * 반환한다. */
static int
md_resolve_bracket_link(MD_CTX* ctx, const MD_LINE* lines, MD_SIZE n_lines,
                        int opener_index, int closer_index,
                        MD_MARK* opener, MD_MARK* closer,
                        MD_MARK* next_opener, MD_MARK* next_closer,
                        int* p_next_index,
                        OFF* last_link_beg, OFF* last_link_end,
                        OFF* last_img_beg, OFF* last_img_end)
{
    MD_LINK_ATTR attr;
    int is_link = false;

    if(next_opener != NULL  &&  next_opener->beg == closer->end) {
        if(next_closer->beg > closer->end + 1) {
            /* '[본문][이름]'처럼 별도의 레이블이 있는지 살핀다. */
            if(!(next_opener->flags & MD_MARK_BRACKET_HASNESTED))
                is_link = md_is_link_reference(ctx, lines, n_lines, next_opener->beg, next_closer->end, &attr);
        } else {
            /* 두 번째 괄호가 비어 있는 '[이름][]'은 앞의 텍스트를 참조 이름으로 쓴다. */
            if(!(opener->flags & MD_MARK_BRACKET_HASNESTED))
                is_link = md_is_link_reference(ctx, lines, n_lines, opener->beg, closer->end, &attr);
        }

        if(is_link < 0)
            return -1;

        if(is_link) {
            /* 두 번째 대괄호 쌍까지 링크 범위에 넣는다. */
            closer->end = next_closer->end;

            /* 다음 순회에서 방금 사용한 레이블을 독립된 링크로 다시 읽지 않는다. */
            *p_next_index = ctx->marks[*p_next_index].next;

            /* 참조 이름 안의 기호는 인라인 요소로 해석하지 않는다. */
            md_disable_marks(ctx, (int) (next_opener - ctx->marks),
                             (int) (next_closer - ctx->marks) + 1);
        }
    } else {
        if(closer->end < ctx->size  &&  CH(closer->end) == _T('(')) {
            /* 대괄호 뒤에 목적지가 직접 오는 인라인 링크를 시도한다. */
            OFF inline_link_end = UINT_MAX;
            int following_mark_index = closer_index + 1;

            is_link = md_is_inline_link_spec(ctx, lines, n_lines, closer->end, &inline_link_end, &attr);
            if(is_link < 0)
                return -1;

            /* 마지막 ')'가 코드처럼 우선순위가 높은 다른 구간 안에 있으면 링크를 닫을 수
             * 없다. */
            if(is_link) {
                while(following_mark_index < ctx->n_marks) {
                    MD_MARK* mark = &ctx->marks[following_mark_index];

                    if(mark->beg >= inline_link_end)
                        break;
                    if((mark->flags & (MD_MARK_OPENER | MD_MARK_RESOLVED)) == (MD_MARK_OPENER | MD_MARK_RESOLVED)) {
                        if(ctx->marks[mark->next].beg >= inline_link_end) {
                            /* 링크 판정을 취소한다. */
                            if(attr.title_needs_free)
                                free(attr.title);
                            is_link = false;
                            break;
                        }

                        following_mark_index = mark->next + 1;
                    } else {
                        following_mark_index++;
                    }
                }
            }

            if(is_link) {
                /* 괄호 안의 주소와 제목까지 링크가 차지한다. */
                closer->end = inline_link_end;
                md_disable_marks(ctx, closer_index+1, following_mark_index);
            }
        }

        if(!is_link) {
            /* 인라인 주소가 없거나 해석에 실패하면 '[이름]'만으로 참조 정의를 찾는다. */
            if(!(opener->flags & MD_MARK_BRACKET_HASNESTED))
                is_link = md_is_link_reference(ctx, lines, n_lines, opener->beg, closer->end, &attr);
            if(is_link < 0)
                return -1;
        }
    }

    if(is_link) {
        /* 이 괄호 쌍을 링크 또는 이미지로 확정한다. */
        opener->flags |= MD_MARK_OPENER | MD_MARK_RESOLVED;
        closer->flags |= MD_MARK_CLOSER | MD_MARK_RESOLVED;

        /* 여는 마크 뒤의 두 칸에 목적지와 제목을 저장한다. */
        MD_ASSERT(ctx->marks[opener_index+1].ch == _T('D'));
        ctx->marks[opener_index+1].beg = attr.dest_beg;
        ctx->marks[opener_index+1].end = attr.dest_end;

        MD_ASSERT(ctx->marks[opener_index+2].ch == _T('D'));
        md_mark_store_ptr(ctx, opener_index+2, attr.title);
        /* 따로 할당한 제목만 나중에 해제하도록 등록한다. */
        if(attr.title_needs_free)
            md_mark_stack_push(ctx, &ctx->ptr_stack, opener_index+2);
        ctx->marks[opener_index+2].prev = attr.title_size;

        if(opener->ch == _T('[')) {
            *last_link_beg = opener->beg;
            *last_link_end = closer->end;
        } else {
            *last_img_beg = opener->beg;
            *last_img_end = closer->end;
        }

        md_analyze_link_contents(ctx, lines, n_lines, opener_index+1, closer_index);

        /* 링크 텍스트 전체가 자동 링크로도 인식되면 바깥 링크만 남긴다. 이슈 #152 참고. */
        if(ctx->parser.flags & MD_FLAG_PERMISSIVEAUTOLINKS) {
            MD_MARK* first_nested;

            first_nested = opener + 1;
            while(first_nested->ch == _T('D')  &&  first_nested < closer)
                first_nested++;

            /* URL 안에 엔티티나 이스케이프가 끼면 닫는 대괄호 직전의 마크가 자동 링크의
             * 끝과 다를 수 있다. */
            if((first_nested->flags & MD_MARK_RESOLVED)  &&
               first_nested->beg == opener->end  &&
               ISANYOF_(first_nested->ch, _T("@:."))  &&
               ctx->marks[first_nested->next].end == closer->beg)
            {
                MD_MARK* last_nested = &ctx->marks[first_nested->next];

                first_nested->ch = _T('D');
                first_nested->flags &= ~MD_MARK_RESOLVED;
                last_nested->ch = _T('D');
                last_nested->flags &= ~MD_MARK_RESOLVED;
            }
        }
    }

    return 0;
}

/* 대괄호 쌍이 각주, 위키 링크, 일반 링크 또는 이미지인지 판별한다. */
static int
md_resolve_brackets(MD_CTX* ctx, const MD_LINE* lines, MD_SIZE n_lines)
{
    int closer_index = ctx->unresolved_link_head;
    OFF last_link_beg = 0;
    OFF last_link_end = 0;
    OFF last_img_beg = 0;
    OFF last_img_end = 0;
    int ret;

    /* 닫는 괄호의 위치순으로 처리하면 안쪽 쌍부터 확정할 수 있다. */
    while(closer_index >= 0) {
        MD_MARK* closer = &ctx->marks[closer_index];
        int opener_index = md_bracket_opener(ctx, closer->prev);
        MD_MARK* opener;
        int next_index = closer->next;
        MD_MARK* next_opener;
        MD_MARK* next_closer;

        if(closer->ch == _T('D')  ||  opener_index < 0) {
            /* 앞선 단계에서 무효가 된 후보는 건너뛴다. */
            closer_index = next_index;
            continue;
        }

        opener = &ctx->marks[opener_index];
        opener->next = closer_index;
        closer->prev = opener_index;
        ctx->marks[opener_index+1].flags |= MD_MARK_DUMMY_BRACKET_CONSUMED;

        if(next_index >= 0) {
            int next_opener_index;
            next_closer = &ctx->marks[next_index];
            next_opener_index = md_bracket_opener(ctx, next_closer->prev);
            next_opener = (next_opener_index >= 0 && next_closer->ch != _T('D'))
                        ? &ctx->marks[next_opener_index] : NULL;
        } else {
            next_opener = NULL;
            next_closer = NULL;
        }

        /* 바로 앞의 '!'까지 포함하면 이미지가 되는지 확인한다. */
        if(opener->flags & MD_MARK_BRACKET_CANBEIMAGE) {
            opener->ch = _T('!');
            opener->beg--;
        }

        /* 바깥 괄호가 안쪽 링크의 주소 중간에서 끝나면 안 된다. 링크 안에 다른 링크를
         * 넣을 수 없지만 이미지에는 이 제한이 적용되지 않는다. */
        if((opener->beg < last_link_beg  &&  closer->end < last_link_end)  ||
           (opener->beg < last_img_beg  &&  closer->end < last_img_end)  ||
           (opener->beg < last_link_end  &&  opener->ch != _T('!')))
        {
            closer_index = next_index;
            continue;
        }

        ret = md_resolve_bracket_footnote(ctx, opener, closer,
                        &last_link_beg, &last_link_end, &closer_index);
        if(ret < 0)
            return -1;
        if(ret > 0)
            continue;

        ret = md_resolve_bracket_wikilink(ctx, lines, n_lines, opener_index, closer_index,
                        opener, closer, next_opener, next_closer,
                        &last_link_beg, &last_link_end, &closer_index);
        if(ret < 0)
            return -1;
        if(ret > 0)
            continue;

        ret = md_resolve_bracket_link(ctx, lines, n_lines, opener_index, closer_index,
                        opener, closer, next_opener, next_closer, &next_index,
                        &last_link_beg, &last_link_end, &last_img_beg, &last_img_end);
        if(ret < 0)
            return -1;

        closer_index = next_index;
    }

    return 0;
}

/* '&'에서 시작하는 엔티티가 맞으면 끝의 세미콜론과 함께 확정한다. */
static void
md_analyze_entity(MD_CTX* ctx, int mark_index)
{
    MD_MARK* opener = &ctx->marks[mark_index];
    MD_MARK* closer;
    OFF off;

    /* 다음 마크가 세미콜론이어야 한다. 사이에 다른 마크가 있다면 엔티티에 허용되지 않는
     * 문자가 있다는 뜻이다. */
    if(mark_index + 1 >= ctx->n_marks)
        return;
    closer = &ctx->marks[mark_index+1];
    if(closer->ch != ';')
        return;

    if(md_is_entity(ctx, opener->beg, closer->end, &off)) {
        MD_ASSERT(off == closer->end);

        md_resolve_range(ctx, mark_index, mark_index+1);
        opener->end = closer->end;
    }
}

/* 다른 구문에서 소비하지 않은 세로줄로 표의 셀 경계를 잡는다. */
static void
md_analyze_table_cell_boundary(MD_CTX* ctx, int mark_index)
{
    MD_MARK* mark = &ctx->marks[mark_index];

    /* FIXME 스포일러 옵션을 켜면 세로줄 두 개를 스포일러에 예약한다. 빈 셀 표기와
     * 충돌하는 이 규칙은 재검토가 필요하다. */
    if((ctx->parser.flags & MD_FLAG_SPOILERS) && mark->end - mark->beg == 2)
        return;

    mark->flags |= MD_MARK_RESOLVED;
    mark->next = -1;

    if(ctx->table_cell_boundaries_head < 0)
        ctx->table_cell_boundaries_head = mark_index;
    else
        ctx->marks[ctx->table_cell_boundaries_tail].next = mark_index;
    ctx->table_cell_boundaries_tail = mark_index;
    ctx->n_table_cell_boundaries += mark->end - mark->beg;
}

/* 긴 강조 마크에서 필요한 개수만큼 떼어 새 마크를 만든다. 수집할 때 남겨 둔 더미 칸이
 * 충분해야 한다. */
static int
md_split_emph_mark(MD_CTX* ctx, int mark_index, SZ n)
{
    MD_MARK* mark = &ctx->marks[mark_index];
    int new_mark_index = mark_index + (mark->end - mark->beg - n);
    MD_MARK* dummy = &ctx->marks[new_mark_index];

    MD_ASSERT(mark->end - mark->beg > n);
    MD_ASSERT(dummy->ch == 'D');

    memcpy(dummy, mark, sizeof(MD_MARK));
    mark->end -= n;
    dummy->beg = mark->end;

    return new_mark_index;
}

/* 별표와 밑줄 묶음에서 짝이 맞는 길이만큼 소비해 강조의 중첩 구조를 만든다. */
static void
md_analyze_emph(MD_CTX* ctx, int mark_index)
{
    MD_MARK* mark = &ctx->marks[mark_index];

    /* 닫을 수 있다면 먼저 앞의 여는 후보와 연결해 본다. */
    if(mark->flags & MD_MARK_POTENTIAL_CLOSER) {
        MD_MARK* opener = NULL;
        int opener_index = 0;
        MD_MARKSTACK* opener_stacks[6];
        int i, n_opener_stacks;
        unsigned flags = mark->flags;

        n_opener_stacks = 0;

        /* 둘 중 한쪽이 열기와 닫기 모두 가능하면 길이 합이 3의 배수인 조합을 제외한다.
         * 두 길이가 각각 3의 배수인 경우는 허용한다. */
        opener_stacks[n_opener_stacks++] = md_emph_stack(ctx, mark->ch, MD_MARK_EMPH_MOD3_0 | MD_MARK_EMPH_OC);
        if((flags & MD_MARK_EMPH_MOD3_MASK) != MD_MARK_EMPH_MOD3_2)
            opener_stacks[n_opener_stacks++] = md_emph_stack(ctx, mark->ch, MD_MARK_EMPH_MOD3_1 | MD_MARK_EMPH_OC);
        if((flags & MD_MARK_EMPH_MOD3_MASK) != MD_MARK_EMPH_MOD3_1)
            opener_stacks[n_opener_stacks++] = md_emph_stack(ctx, mark->ch, MD_MARK_EMPH_MOD3_2 | MD_MARK_EMPH_OC);
        opener_stacks[n_opener_stacks++] = md_emph_stack(ctx, mark->ch, MD_MARK_EMPH_MOD3_0);
        if(!(flags & MD_MARK_EMPH_OC)  ||  (flags & MD_MARK_EMPH_MOD3_MASK) != MD_MARK_EMPH_MOD3_2)
            opener_stacks[n_opener_stacks++] = md_emph_stack(ctx, mark->ch, MD_MARK_EMPH_MOD3_1);
        if(!(flags & MD_MARK_EMPH_OC)  ||  (flags & MD_MARK_EMPH_MOD3_MASK) != MD_MARK_EMPH_MOD3_1)
            opener_stacks[n_opener_stacks++] = md_emph_stack(ctx, mark->ch, MD_MARK_EMPH_MOD3_2);

        /* 허용된 스택들 중 가장 최근에 나온 여는 기호를 택한다. */
        for(i = 0; i < n_opener_stacks; i++) {
            if(opener_stacks[i]->top >= 0) {
                int m_index = opener_stacks[i]->top;
                MD_MARK* m = &ctx->marks[m_index];

                if(opener == NULL  ||  m->end > opener->end) {
                    opener_index = m_index;
                    opener = m;
                }
            }
        }

        /* 짝의 길이가 다르면 긴 쪽을 나눠서 연결한다. */
        if(opener != NULL) {
            SZ opener_size = opener->end - opener->beg;
            SZ closer_size = mark->end - mark->beg;
            MD_MARKSTACK* stack = md_opener_stack(ctx, opener_index);

            if(opener_size > closer_size) {
                opener_index = md_split_emph_mark(ctx, opener_index, closer_size);
                md_mark_stack_push(ctx, stack, opener_index);
            } else if(opener_size < closer_size) {
                md_split_emph_mark(ctx, mark_index, closer_size - opener_size);
            }

            md_pop_openers(ctx, opener_index);
            md_resolve_range(ctx, opener_index, mark_index);
            return;
        }
    }

    /* 닫는 데 쓰지 못한 마크는 여는 후보로 남길 수 있다. */
    if(mark->flags & MD_MARK_POTENTIAL_OPENER)
        md_mark_stack_push(ctx, md_emph_stack(ctx, mark->ch, mark->flags), mark_index);
}

/* 구분자 종류와 길이로 짝을 찾는 인라인 확장 문법의 공통 처리다. */
static void
md_analyze_generic(MD_CTX* ctx, int mark_index)
{
    MD_MARK* mark = &ctx->marks[mark_index];
    MD_MARKSTACK* stack = md_opener_stack(ctx, mark_index);

    if((mark->flags & MD_MARK_POTENTIAL_CLOSER)  &&  stack->top >= 0) {
        int opener_index = stack->top;

        md_pop_openers(ctx, opener_index);
        md_resolve_range(ctx, opener_index, mark_index);
        return;
    }

    if(mark->flags & MD_MARK_POTENTIAL_OPENER)
        md_mark_stack_push(ctx, stack, mark_index);
}

/* 달러 기호의 개수로 인라인 수식과 별도 표시 수식의 경계를 구분한다. */
static void
md_analyze_dollar(MD_CTX* ctx, int mark_index)
{
    MD_MARK* mark = &ctx->marks[mark_index];

    if((mark->flags & MD_MARK_POTENTIAL_CLOSER)  &&  DOLLAR_OPENERS.top >= 0) {
        /* 여는 쪽과 달러 기호 개수가 다르면 이 기호로 닫지 않는다. */
        MD_MARK* opener = &ctx->marks[DOLLAR_OPENERS.top];
        int opener_index = DOLLAR_OPENERS.top;
        MD_MARK* closer = mark;
        int closer_index = mark_index;

        if(opener->end - opener->beg == closer->end - closer->beg) {
            /* 같은 길이의 닫는 기호를 찾았다. */
            md_pop_openers(ctx, opener_index);
            md_disable_marks(ctx, opener_index+1, closer_index);
            md_resolve_range(ctx, opener_index, closer_index);

            /* 수식 안에서는 중첩을 허용하지 않으므로 남은 여는 후보를 버린다. */
            DOLLAR_OPENERS.top = -1;
            return;
        }
    }

    if(mark->flags & MD_MARK_POTENTIAL_OPENER)
        md_mark_stack_push(ctx, &DOLLAR_OPENERS, mark_index);
}

/* 왼쪽으로 이동하며 이미 다른 구문에 쓰인 마크가 있는지 확인한다. */
static MD_MARK*
md_scan_left_for_resolved_mark(MD_CTX* ctx, MD_MARK* mark_from, OFF off, MD_MARK** p_cursor)
{
    MD_MARK* mark;

    for(mark = mark_from; mark >= ctx->marks; mark--) {
        if(mark->ch == 'D'  ||  mark->beg > off)
            continue;
        if(mark->beg <= off  &&  off < mark->end  &&  (mark->flags & MD_MARK_RESOLVED)) {
            if(p_cursor != NULL)
                *p_cursor = mark;
            return mark;
        }
        if(mark->end <= off)
            break;
    }

    if(p_cursor != NULL)
        *p_cursor = mark;
    return NULL;
}

/* 오른쪽도 탐색 위치를 기억해 같은 마크를 반복해서 조사하지 않는다. */
static MD_MARK*
md_scan_right_for_resolved_mark(MD_CTX* ctx, MD_MARK* mark_from, OFF off, MD_MARK** p_cursor)
{
    MD_MARK* mark;

    for(mark = mark_from; mark < ctx->marks + ctx->n_marks; mark++) {
        if(mark->ch == 'D'  ||  mark->end <= off)
            continue;
        if(mark->beg <= off  &&  off < mark->end  &&  (mark->flags & MD_MARK_RESOLVED)) {
            if(p_cursor != NULL)
                *p_cursor = mark;
            return mark;
        }
        if(mark->beg > off)
            break;
    }

    if(p_cursor != NULL)
        *p_cursor = mark;
    return NULL;
}

/* 자동 링크의 사용자 이름이나 호스트를 구분자로 나눠 읽고 유효한 부분의 개수를 센다. */
static int
md_analyze_permissive_autolink_segment(MD_CTX* ctx, OFF off, OFF end, OFF* p_end,
            int scan_backwards, MD_CHAR component_delim, const MD_CHAR* word_extra,
            const MD_CHAR* word_delims, MD_MARK** p_cursor)
{
    int n_components = 0;
    int n_open_brackets = 0;
    bool seen_word_delim = true;
    bool seen_component_delim = true;
    OFF component_beg = off;

    if(word_extra == NULL)
        word_extra = _T("");
    if(word_delims == NULL)
        word_delims = _T("");

    while(off != end) {
        if(scan_backwards)
            off--;

        /* 추가 문자나 구분자가 이미 다른 구문에 쓰였다면 주소에 넣지 않는다. */
        if(!ISALNUM(off)  &&  !ISWHITESPACE(off)) {
            if((!scan_backwards && md_scan_right_for_resolved_mark(ctx, *p_cursor, off, p_cursor) != NULL)  ||
               (scan_backwards && md_scan_left_for_resolved_mark(ctx, *p_cursor, off, p_cursor) != NULL)) {
                if(scan_backwards)
                    off++;
                break;
            }
        }

        /* 자동 링크가 괄호로 둘러싸인 경우 바깥 괄호까지 포함하지 않도록 짝을 센다. */
        if(!scan_backwards) {
            if(CH(off) == _T('(')) {
                n_open_brackets++;
            } else if(CH(off) == _T(')')) {
                if(n_open_brackets <= 0)
                    break;
                n_open_brackets--;
            }
        }

        if(ISALNUM(off)  ||  ISANYOF(off, word_extra)) {
            seen_word_delim = false;
            seen_component_delim = false;
        } else {
            if(seen_word_delim)
                break;

            if(ISANYOF(off, word_delims)) {
                seen_word_delim = true;
            } else if(component_delim != _T('\0')  &&  CH(off) == component_delim) {
                if(seen_component_delim)
                    break;
                seen_component_delim = true;
                component_beg = off;
                n_components++;
            } else {
                if(scan_backwards)
                    off++;
                break;
            }
        }

        if(!scan_backwards)
            off++;
    }

    /* 마지막에 잘못 소비한 구분자를 주소에서 뺀다. */
    if(off != component_beg  &&  (seen_word_delim || seen_component_delim))
        off = (scan_backwards ? off+1 : off-1);

    if(off != component_beg)
        n_components++;

    if(n_open_brackets != 0)
        return -1;

    *p_end = off;
    return n_components;
}

/* 꺾쇠괄호 없는 자동 링크는 후보 기호에서 양쪽으로 범위를 넓혀 가며 본문과의 경계를
 * 찾는다. */
static void
md_analyze_permissive_autolink(MD_CTX* ctx, int mark_index)
{
    MD_MARK* opener = &ctx->marks[mark_index];
    MD_MARK* closer = &ctx->marks[mark_index + 1];  /* 닫는 마크로 예약한 칸 */
    OFF line_beg = closer->beg;     /* 수집 단계에서 저장한 줄 시작 */
    OFF line_end = closer->end;     /* 같은 줄의 끝 */
    OFF beg = opener->beg;
    OFF end = opener->end;
    MD_MARK* left_cursor = opener;
    MD_MARK* right_cursor = opener;
    bool tail_trimmed = false;

    MD_ASSERT(closer->ch == 'D');

    /* '@'에서 왼쪽으로 거슬러 올라가 사용자 이름을 구한다. */
    if(opener->ch == '@') {
        MD_ASSERT(CH(opener->beg) == _T('@'));
        if(md_analyze_permissive_autolink_segment(ctx, beg, line_beg, &beg, true,
                _T('\0'), NULL, _T(".-_+"), &left_cursor) < 1)
            return;

        /* 이름 앞에 'mailto:'나 'xmpp:'가 있으면 함께 포함한다. */
        if(beg >= 7  &&  md_ascii_eq(_T("mailto:"), STR(beg-7), 7))
            beg -= 7;
        else if(beg >= 5  &&  md_ascii_eq(_T("xmpp:"), STR(beg-5), 5))
            beg -= 5;
        else
            opener->flags |= MD_MARK_AUTOLINK_MISSING_MAILTO;
    }

    /* 주소 앞이 줄 시작, 공백, 허용된 문장 부호 또는 이미 확정된 여는 마크인지 확인한다. */
    if(beg > line_beg  &&  !ISUNICODEWHITESPACEBEFORE(beg)  &&  !ISANYOF(beg-1, _T("({["))) {
        MD_MARK* mark;

        mark = md_scan_left_for_resolved_mark(ctx, left_cursor, beg-1, &left_cursor);
        if(mark == NULL  ||  !(mark->flags & MD_MARK_OPENER))
            return;
    }

    /* 스킴이 명시되면 'http://localhost'처럼 한 부분짜리 호스트도 된다. www와 이메일은
     * 점으로 나뉜 부분이 적어도 두 개 필요하다. */
    if(md_analyze_permissive_autolink_segment(ctx, end, line_end, &end, false,
            _T('.'), NULL, _T("-_"), &right_cursor) < (opener->ch == ':' ? 1 : 2))
        return;

    if(opener->ch != '@') {
        /* 포트 번호가 있으면 이어서 읽는다. */
        if(end+1 < line_end  &&  CH(end) == _T(':')  &&  ISDIGIT(end+1)) {
            end += 2;
            while(end < line_end  &&  ISDIGIT(end))
                end++;
        }
    }

    /* 이미 검사했던 범위면 일찍 멈춘다. 이슈 #464 참고. */
    if(end < ctx->permissive_autolink_tail_horizon)
        return;

    if(opener->ch != '@' && end < line_end && ISANYOF(end, _T("/?#"))) {
        OFF tail_beg = end;
        OFF off = end;
        OFF scan_end;
        int n_open_parens = 0;
        int n_close_parens = 0;
        int n_open_brackets = 0;
        int n_close_brackets = 0;
        int n_open_braces = 0;
        int n_close_braces = 0;
        MD_MARK* cursor;

        /* 공백이나 '<'까지 URL의 나머지를 읽되 이미 확정된 마크다운 요소를 가로지르지
         * 않는다. */
        while(off < line_end) {
            SZ char_size;
            int codepoint = md_decode_unicode(ctx->text, off, ctx->size, &char_size);

            if(ISUNICODEWHITESPACE_(codepoint) || codepoint == '<' ||
                    codepoint < 0x20 || codepoint == 0x7f)
                break;
            if(codepoint >= 128) {
                off += char_size;
                continue;
            }

            if(!ISALNUM(off)) {
                MD_MARK* mark = md_scan_right_for_resolved_mark(ctx, right_cursor, off, &right_cursor);

                if(mark != NULL) {
                    /* 엔티티와 이스케이프는 중첩 요소가 아니라 주소 안의 문자로
                     * 취급한다. */
                    if(mark->ch == _T('&')  ||  (mark->ch == _T('\\')  &&  !ISNEWLINE(mark->beg+1))) {
                        off = mark->end;
                        continue;
                    }
                    break;
                }
            }

            switch(CH(off)) {
                case _T('('):   n_open_parens++; break;
                case _T(')'):   n_close_parens++; break;
                case _T('['):   n_open_brackets++; break;
                case _T(']'):   n_close_brackets++; break;
                case _T('{'):   n_open_braces++; break;
                case _T('}'):   n_close_braces++; break;
            }
            off++;
        }
        scan_end = off;

        /* 문장 끝의 부호와 짝이 없는 닫는 괄호는 주소 바깥의 본문에 남긴다. */
        cursor = right_cursor;
        while(off > tail_beg) {
            MD_MARK* mark = md_scan_left_for_resolved_mark(ctx, cursor, off-1, &cursor);
            bool is_terminal_punct = ISANYOF(off-1, _T("?!.,:;*_~'\""));

            if(mark != NULL) {
                if(mark->ch == _T(';'))
                    mark = &ctx->marks[mark->prev];     /* '&' 마크가 엔티티 전체를 가리킨다. */
                if(mark->ch == _T('&')  ||  is_terminal_punct)
                    off = mark->beg;
                else
                    break;
            } else if(CH(off-1) == _T(')')  &&  n_close_parens > n_open_parens) {
                n_close_parens--;
                off--;
            } else if(CH(off-1) == _T(']')  &&  n_close_brackets > n_open_brackets) {
                n_close_brackets--;
                off--;
            } else if(CH(off-1) == _T('}')  &&  n_close_braces > n_open_braces) {
                n_close_braces--;
                off--;
            } else if(is_terminal_punct) {
                off--;
            } else {
                break;
            }
        }
        end = off;
        tail_trimmed = (end < scan_end);
    }

    /* 주소 바로 뒤도 줄 끝, 공백, 허용된 문장 부호 또는 확정된 닫는 마크여야 한다. */
    if(!tail_trimmed && end < line_end && !ISUNICODEWHITESPACE(end) &&
            !ISANYOF(end, _T(")}].!?,;")) &&
            !(opener->ch != '@' && ISANYOF(end, _T(":*_~'\"<")))) {
        MD_MARK* mark;

        mark = md_scan_right_for_resolved_mark(ctx, right_cursor, end, &right_cursor);
        if(mark == NULL  ||  !(mark->flags & MD_MARK_CLOSER)) {
            ctx->permissive_autolink_tail_horizon = end;
            return;
        }
    }

    /* 양쪽 경계가 확인됐으므로 자동 링크로 확정한다. */
    opener->beg = beg;
    opener->end = beg;
    closer->beg = end;
    closer->end = end;
    closer->ch = opener->ch;
    md_resolve_range(ctx, mark_index, mark_index + 1);
}

#define MD_ANALYZE_NOSKIP_EMPH  0x01

/* 이번 단계에 지정된 기호만 검사해 우선순위가 높은 구문의 판정을 유지한다. */
static inline void
md_analyze_marks(MD_CTX* ctx, const MD_LINE* lines, MD_SIZE n_lines,
                 int mark_beg, int mark_end, const CHAR* mark_chars, const CHAR* noskip_mark_chars)
{
    int i = mark_beg;
    OFF last_end = lines[0].beg;

    MD_UNUSED(lines);
    MD_UNUSED(n_lines);

    while(i < mark_end) {
        MD_MARK* mark = &ctx->marks[i];

        /* 이미 짝이 맞은 구간은 통째로 건너뛴다. */
        if(mark->flags & MD_MARK_RESOLVED) {
            if((mark->flags & MD_MARK_OPENER)  &&
               (noskip_mark_chars == NULL || !(ISANYOF_(mark->ch, noskip_mark_chars))))
            {
                MD_ASSERT(i < mark->next);
                i = mark->next + 1;
            } else {
                i++;
            }
            continue;
        }

        /* 이번 단계에서 다루지 않는 기호를 건너뛴다. */
        if(!ISANYOF_(mark->ch, mark_chars)) {
            i++;
            continue;
        }

        /* 앞서 범위가 늘어난 마크가 이 자리까지 덮을 수 있다. */
        if(mark->beg < last_end) {
            i++;
            continue;
        }

        /* 기호에 맞는 분석 함수를 호출한다. */
        switch(mark->ch) {
            case '[':   MD_FALLTHROUGH();
            case '!':   MD_FALLTHROUGH();
            case ']':   md_analyze_bracket(ctx, i); break;
            case '&':   md_analyze_entity(ctx, i); break;
            case '_':   MD_FALLTHROUGH();
            case '*':   md_analyze_emph(ctx, i); break;
            case '$':   md_analyze_dollar(ctx, i); break;
            case '.':   MD_FALLTHROUGH();
            case ':':   MD_FALLTHROUGH();
            case '@':   md_analyze_permissive_autolink(ctx, i); break;
            case '|':
                /* 스포일러는 세로줄이 정확히 두 개여야 한다. 표와 위키 링크 때문에 모은
                 * 다른 길이의 묶음은 짝짓지 않는다. */
                if(mark->end - mark->beg == 2)
                    md_analyze_generic(ctx, i);
                break;
            case '~':   MD_FALLTHROUGH();
            case '^':   MD_FALLTHROUGH();
            case '=':   MD_FALLTHROUGH();
            case '+':   md_analyze_generic(ctx, i); break;
        }

        if(mark->flags & MD_MARK_RESOLVED) {
            if(mark->flags & MD_MARK_OPENER)
                last_end = ctx->marks[mark->next].end;
            else
                last_end = mark->end;
        }

        i++;
    }
}

/* 한 블록에서 마크를 수집한 뒤 구문별 우선순위에 따라 해석한다. */
static int
md_analyze_inlines(MD_CTX* ctx, const MD_LINE* lines, MD_SIZE n_lines, int table_mode)
{
    int i;
    int ret;

    /* 이전 블록의 마크 개수를 초기화하고 저장 공간은 재사용한다. */
    ctx->n_marks = 0;

    /* 원문에서 의미 있는 위치를 모은다. */
    MD_CHECK(md_collect_marks(ctx, lines, n_lines, table_mode));

    /* 먼저 대괄호의 짝을 찾아 링크와 위키 링크, 각주를 판별한다. */
    md_analyze_marks(ctx, lines, n_lines, 0, ctx->n_marks, _T("[]!"), NULL);
    MD_CHECK(md_resolve_brackets(ctx, lines, n_lines));
    BRACKET_OPENERS.top = -1;
    ctx->unresolved_link_head = -1;
    ctx->unresolved_link_tail = -1;

    if(table_mode) {
        /* 표에서는 링크나 코드 안의 세로줄을 제외한 뒤 셀을 나눈다. */
        MD_ASSERT(n_lines == 1);
        ctx->n_table_cell_boundaries = 0;
        for(i = 0; i < ctx->n_marks; i++) {
            if(!(ctx->marks[i].flags & MD_MARK_RESOLVED)  &&  ctx->marks[i].ch == '|')
                md_analyze_table_cell_boundary(ctx, i);
        }
        return ret;
    }

    /* 나머지 본문에서 강조와 자동 링크 등을 찾는다. */
    md_analyze_link_contents(ctx, lines, n_lines, 0, ctx->n_marks);

abort:
    return ret;
}

/* 주어진 텍스트 구간 안에서 허용한 인라인 문법만 적용한다. 링크 텍스트도 이 함수로 별도
 * 분석한다. */
static void
md_analyze_link_contents(MD_CTX* ctx, const MD_LINE* lines, MD_SIZE n_lines,
                         int mark_beg, int mark_end)
{
    int i;
    CHAR emph_mark_types[16];
    SZ n_emph_mark_types = 0;

    emph_mark_types[n_emph_mark_types++] = _T('&');
    emph_mark_types[n_emph_mark_types++] = _T('*');
    emph_mark_types[n_emph_mark_types++] = _T('_');
    if(ctx->parser.flags & MD_FLAG_LATEXMATHSPANS)
        emph_mark_types[n_emph_mark_types++] = _T('$');
    if(ctx->parser.flags & MD_FLAG_HIGHLIGHT)
        emph_mark_types[n_emph_mark_types++] = _T('=');
    if(ctx->parser.flags & MD_FLAG_INSERT)
        emph_mark_types[n_emph_mark_types++] = _T('+');
    if(ctx->parser.flags & MD_FLAG_SPOILERS)
        emph_mark_types[n_emph_mark_types++] = _T('|');
    if(ctx->parser.flags & MD_FLAG_SUPERSCRIPTS)
        emph_mark_types[n_emph_mark_types++] = _T('^');
    if((ctx->parser.flags & MD_FLAG_STRIKETHROUGH) || (ctx->parser.flags & MD_FLAG_SUBSCRIPTS))
        emph_mark_types[n_emph_mark_types++] = _T('~');
    emph_mark_types[n_emph_mark_types] = _T('\0');
    md_analyze_marks(ctx, lines, n_lines, mark_beg, mark_end, emph_mark_types, NULL);

    if(ctx->parser.flags & MD_FLAG_PERMISSIVEAUTOLINKS) {
        /* 자동 링크는 처음 발견한 기호에서 양쪽으로 늘어날 수 있다. 앞에서 확정한 구간을
         * 침범하지 않도록 가장 나중에 처리한다. */
        CHAR autolink_mark_types[16];
        SZ n_autolink_mark_types = 0;

        if(ctx->parser.flags & MD_FLAG_PERMISSIVEEMAILAUTOLINKS)
            autolink_mark_types[n_autolink_mark_types++] = _T('@');
        if(ctx->parser.flags & MD_FLAG_PERMISSIVEURLAUTOLINKS)
            autolink_mark_types[n_autolink_mark_types++] = _T(':');
        if(ctx->parser.flags & MD_FLAG_PERMISSIVEWWWAUTOLINKS)
            autolink_mark_types[n_autolink_mark_types++] = _T('.');
        autolink_mark_types[n_autolink_mark_types] = _T('\0');
        md_analyze_marks(ctx, lines, n_lines, mark_beg, mark_end, autolink_mark_types, emph_mark_types);
    }

    for(i = 0; i < (int) SIZEOF_ARRAY(ctx->opener_stacks); i++)
        ctx->opener_stacks[i].top = -1;
}

/* 마크에 저장한 주소와 제목을 속성으로 만들어 링크나 이미지의 시작·종료 콜백에 넘긴다. */
static int
md_enter_leave_span_a(MD_CTX* ctx, int enter, MD_SPANTYPE type,
                      const CHAR* dest, SZ dest_size, int is_autolink,
                      const CHAR* title, SZ title_size)
{
    MD_ATTRIBUTE_BUILD href_build = { 0 };
    MD_ATTRIBUTE_BUILD title_build = { 0 };
    MD_SPAN_A_DETAIL det;
    int ret = 0;

    /* MD_SPAN_A_DETAIL과 MD_SPAN_IMG_DETAIL의 공통 필드가 메모리에서 같은 위치에 있다는
     * 전제다. */
    memset(&det, 0, sizeof(MD_SPAN_A_DETAIL));
    MD_CHECK(md_build_attribute(ctx, dest, dest_size,
                    (is_autolink ? MD_BUILD_ATTR_NO_ESCAPES : 0),
                    &det.href, &href_build));
    MD_CHECK(md_build_attribute(ctx, title, title_size, 0, &det.title, &title_build));
    det.is_autolink = is_autolink;
    if(enter)
        MD_ENTER_SPAN(type, &det);
    else
        MD_LEAVE_SPAN(type, &det);

abort:
    md_free_attribute(ctx, &href_build);
    md_free_attribute(ctx, &title_build);
    return ret;
}

/* 위키 링크의 목적지를 콜백에서 사용할 속성으로 준비한다. */
static int
md_enter_leave_span_wikilink(MD_CTX* ctx, int enter, const CHAR* target, SZ target_size)
{
    MD_ATTRIBUTE_BUILD target_build = { 0 };
    MD_SPAN_WIKILINK_DETAIL det;
    int ret = 0;

    memset(&det, 0, sizeof(MD_SPAN_WIKILINK_DETAIL));
    MD_CHECK(md_build_attribute(ctx, target, target_size, 0, &det.target, &target_build));

    if (enter)
        MD_ENTER_SPAN(MD_SPAN_WIKILINK, &det);
    else
        MD_LEAVE_SPAN(MD_SPAN_WIKILINK, &det);

abort:
    md_free_attribute(ctx, &target_build);
    return ret;
}

/* 각주의 번호, 레이블과 이번 인용의 순번을 콜백에 전달한다. */
static int
md_enter_leave_span_footnote_ref(MD_CTX* ctx, unsigned int id,
                                 unsigned int ref_id, const CHAR* label, SZ label_size)
{
    MD_ATTRIBUTE_BUILD label_build = { 0 };
    MD_SPAN_FOOTNOTE_REF_DETAIL det;
    int ret = 0;

    memset(&det, 0, sizeof(MD_SPAN_FOOTNOTE_REF_DETAIL));
    det.id = id;
    det.ref_id = ref_id;
    MD_CHECK(md_build_attribute(ctx, label, label_size, 0,
                                &det.label, &label_build));

    MD_ENTER_SPAN(MD_SPAN_FOOTNOTE_REF, &det);
    MD_LEAVE_SPAN(MD_SPAN_FOOTNOTE_REF, &det);

abort:
    md_free_attribute(ctx, &label_build);
    return ret;
}


/* 확정된 마크를 원문 순서대로 따라가며 본문과 인라인 요소의 경계를 콜백으로 알린다. */
static int
md_process_inlines(MD_CTX* ctx, const MD_LINE* lines, MD_SIZE n_lines)
{
    MD_TEXTTYPE text_type;
    const MD_LINE* line = lines;
    MD_MARK* mark;
    OFF off = lines[0].beg;
    OFF end = lines[n_lines-1].end;
    OFF tmp;
    int enforce_hardbreak = 0;
    int ret = 0;

    /* 처음으로 확정된 마크를 찾는다. 실제 마크가 없어도 마지막 줄 뒤에 더미 하나가
     * 보장된다. */
    mark = ctx->marks;
    while(!(mark->flags & MD_MARK_RESOLVED))
        mark++;

    text_type = MD_TEXT_NORMAL;

    while(1) {
        /* 다음 마크와 줄 끝 중 먼저 만나는 곳까지 본문을 보낸다. */
        tmp = (line->end < mark->beg ? line->end : mark->beg);
        if(tmp > off) {
            MD_TEXT(text_type, STR(off), tmp - off);
            off = tmp;
        }

        /* 마크에 도달하면 기호에 맞는 처리를 하고 다음 마크로 진행한다. */
        if(off >= mark->beg) {
            switch(mark->ch) {
                case '\\':      /* 역슬래시 이스케이프 */
                    if(ISNEWLINE(mark->beg+1))
                        enforce_hardbreak = 1;
                    else
                        MD_TEXT(text_type, STR(mark->beg+1), 1);
                    break;

                case ' ':       /* 한 칸으로 줄일 공백 */
                    MD_TEXT(text_type, _T(" "), 1);
                    break;

                case '`':       /* 인라인 코드 */
                    if(mark->flags & MD_MARK_OPENER) {
                        MD_ENTER_SPAN(MD_SPAN_CODE, NULL);
                        text_type = MD_TEXT_CODE;
                    } else {
                        MD_LEAVE_SPAN(MD_SPAN_CODE, NULL);
                        text_type = MD_TEXT_NORMAL;
                    }
                    break;

                case '_':       /* 밑줄 옵션이 꺼져 있으면 아래의 강조 처리로 이어진다. */
                    if(ctx->parser.flags & MD_FLAG_UNDERLINE) {
                        if(mark->flags & MD_MARK_OPENER) {
                            while(off < mark->end) {
                                MD_ENTER_SPAN(MD_SPAN_U, NULL);
                                off++;
                            }
                        } else {
                            while(off < mark->end) {
                                MD_LEAVE_SPAN(MD_SPAN_U, NULL);
                                off++;
                            }
                        }
                        break;
                    }
                    MD_FALLTHROUGH();

                case '*':       /* 강조와 강한 강조 */
                    if(mark->flags & MD_MARK_OPENER) {
                        if((mark->end - off) % 2) {
                            MD_ENTER_SPAN(MD_SPAN_EM, NULL);
                            off++;
                        }
                        while(off + 1 < mark->end) {
                            MD_ENTER_SPAN(MD_SPAN_STRONG, NULL);
                            off += 2;
                        }
                    } else {
                        while(off + 1 < mark->end) {
                            MD_LEAVE_SPAN(MD_SPAN_STRONG, NULL);
                            off += 2;
                        }
                        if((mark->end - off) % 2) {
                            MD_LEAVE_SPAN(MD_SPAN_EM, NULL);
                            off++;
                        }
                    }
                    break;

                case '~':
                    if(mark->end - mark->beg == 1  &&  (ctx->parser.flags & MD_FLAG_SUBSCRIPTS)) {
                        if(mark->flags & MD_MARK_OPENER)
                            MD_ENTER_SPAN(MD_SPAN_SUBSCRIPT, NULL);
                        else
                            MD_LEAVE_SPAN(MD_SPAN_SUBSCRIPT, NULL);
                    } else {
                        if(mark->flags & MD_MARK_OPENER)
                            MD_ENTER_SPAN(MD_SPAN_DEL, NULL);
                        else
                            MD_LEAVE_SPAN(MD_SPAN_DEL, NULL);
                    }
                    break;

                case '^':
                    if(mark->flags & MD_MARK_OPENER)
                        MD_ENTER_SPAN(MD_SPAN_SUPERSCRIPT, NULL);
                    else
                        MD_LEAVE_SPAN(MD_SPAN_SUPERSCRIPT, NULL);
                    break;

                case '|':
                    if(mark->end - mark->beg == 2) {
                        if(mark->flags & MD_MARK_OPENER)
                            MD_ENTER_SPAN(MD_SPAN_SPOILER, NULL);
                        else
                            MD_LEAVE_SPAN(MD_SPAN_SPOILER, NULL);
                    }
                    break;

                case '=':
                    if(mark->end - mark->beg == 2) {
                        if(mark->flags & MD_MARK_OPENER)
                            MD_ENTER_SPAN(MD_SPAN_MARK, NULL);
                        else
                            MD_LEAVE_SPAN(MD_SPAN_MARK, NULL);
                    }
                    break;

                case '+':
                    if(mark->end - mark->beg == 2) {
                        if(mark->flags & MD_MARK_OPENER)
                            MD_ENTER_SPAN(MD_SPAN_INS, NULL);
                        else
                            MD_LEAVE_SPAN(MD_SPAN_INS, NULL);
                    }
                    break;

                case '$':
                    if(mark->flags & MD_MARK_OPENER) {
                        MD_ENTER_SPAN((mark->end - off) % 2 ? MD_SPAN_LATEXMATH : MD_SPAN_LATEXMATH_DISPLAY, NULL);
                        text_type = MD_TEXT_LATEXMATH;
                    } else {
                        MD_LEAVE_SPAN((mark->end - off) % 2 ? MD_SPAN_LATEXMATH : MD_SPAN_LATEXMATH_DISPLAY, NULL);
                        text_type = MD_TEXT_NORMAL;
                    }
                    break;

                case '[':       /* 각주 참조, 링크, 위키 링크 또는 이미지 */
                case '!':
                case ']':
                {
                    const MD_MARK* opener = (mark->ch != ']' ? mark : &ctx->marks[mark->prev]);
                    const MD_MARK* closer = &ctx->marks[opener->next];
                    const MD_MARK* dest_mark;
                    const MD_MARK* title_mark;

                    /* 각주 참조는 내부에 텍스트가 없는 독립 요소다. 여는 마크에서 시작과
                     * 끝을 모두 전달한다. */
                    if(opener->flags & MD_MARK_BRACKET_FOOTNOTEREF) {
                        MD_MARK* index_mark = (MD_MARK*) opener + 1;
                        MD_ASSERT(mark->ch != ']');
                        MD_ASSERT(index_mark->ch == 'D');
                        MD_CHECK(md_enter_leave_span_footnote_ref(ctx,
                                      (unsigned int) index_mark->beg,
                                      (unsigned int) index_mark->end,
                                      STR(opener->end), closer->beg - opener->end));
                        /* 여는 마크의 끝을 '[^이름]' 뒤까지 옮겨 아래에서 레이블과 닫는
                         * 괄호를 한꺼번에 건너뛴다. */
                        mark->end = closer->end;
                        break;
                    }

                    if ((opener->ch == '[' && closer->ch == ']') &&
                        opener->end - opener->beg >= 2 &&
                        closer->end - closer->beg >= 2)
                    {
                        int has_label = (opener->end - opener->beg > 2);
                        SZ target_sz;

                        if(has_label)
                            target_sz = opener->end - (opener->beg+2);
                        else
                            target_sz = closer->beg - opener->end;

                        MD_CHECK(md_enter_leave_span_wikilink(ctx, (mark->ch != ']'),
                                 has_label ? STR(opener->beg+2) : STR(opener->end),
                                 target_sz));

                        break;
                    }

                    dest_mark = opener+1;
                    MD_ASSERT(dest_mark->ch == 'D');
                    title_mark = opener+2;
                    MD_ASSERT(title_mark->ch == 'D');

                    MD_CHECK(md_enter_leave_span_a(ctx, (mark->ch != ']'),
                                (opener->ch == '!' ? MD_SPAN_IMG : MD_SPAN_A),
                                STR(dest_mark->beg), dest_mark->end - dest_mark->beg, false,
                                md_mark_get_ptr(ctx, (int)(title_mark - ctx->marks)),
								title_mark->prev));

                    /* 링크나 이미지의 닫는 부분은 여러 줄에 걸칠 수 있다. */
                    if(mark->ch == ']') {
                        while(mark->end > line->end)
                            line++;
                    }

                    break;
                }

                case '<':
                case '>':       /* 자동 링크 또는 HTML */
                    if(!(mark->flags & MD_MARK_AUTOLINK)) {
                        /* 원문 HTML 구간이다. */
                        if(mark->flags & MD_MARK_OPENER)
                            text_type = MD_TEXT_HTML;
                        else
                            text_type = MD_TEXT_NORMAL;
                        break;
                    }
                    /* 자동 링크라면 아래 공통 처리로 이어진다. */
                    MD_FALLTHROUGH();

                case '@':       /* 이메일 자동 링크 */
                case ':':       /* URL 자동 링크 */
                case '.':       /* www 자동 링크 */
                {
                    MD_MARK* opener = ((mark->flags & MD_MARK_OPENER) ? mark : &ctx->marks[mark->prev]);
                    MD_MARK* closer = &ctx->marks[opener->next];
                    const CHAR* dest = STR(opener->end);
                    SZ dest_size = closer->beg - opener->end;

                    /* 꺾쇠괄호 없는 자동 링크의 끝은 마크를 수집한 뒤에 정해진다. 미리
                     * 마련한 닫는 칸의 배열 순서가 실제 원문 위치와 다를 수 있다. */
                    if(mark->flags & MD_MARK_OPENER)
                        closer->flags |= MD_MARK_VALIDPERMISSIVEAUTOLINK;

                    if(opener->ch == '.' ||
                        (ISANYOF2_(opener->ch, _T('@'), _T('<')) && (opener->flags & MD_MARK_AUTOLINK_MISSING_MAILTO)))
                    {
                        dest_size += 7;
                        MD_TEMP_BUFFER(dest_size * sizeof(CHAR));
                        memcpy(ctx->buffer,
                                (opener->ch == '.' ? _T("http://") : _T("mailto:")),
                                7 * sizeof(CHAR));
                        memcpy(ctx->buffer + 7, dest, (dest_size-7) * sizeof(CHAR));
                        dest = ctx->buffer;
                    }

                    if(closer->flags & MD_MARK_VALIDPERMISSIVEAUTOLINK)
                        MD_CHECK(md_enter_leave_span_a(ctx, (mark->flags & MD_MARK_OPENER),
                                    MD_SPAN_A, dest, dest_size, true, NULL, 0));
                    break;
                }

                case '&':       /* 엔티티 */
                    MD_TEXT(MD_TEXT_ENTITY, STR(mark->beg), mark->end - mark->beg);
                    break;

                case '\0':
                    MD_TEXT(MD_TEXT_NULLCHAR, _T(""), 1);
                    break;

                case 127:
                    goto abort;
            }

            off = mark->end;

            /* 아직 확정되지 않은 마크를 지나 다음 경계로 이동한다. */
            mark++;
            while(!(mark->flags & MD_MARK_RESOLVED)  ||  mark->beg < off)
                mark++;
        }

        /* 줄 끝이면 구문에 맞게 줄바꿈을 처리한 뒤 다음 줄로 넘어간다. */
        if(off >= line->end) {
            /* 마지막 줄이면 더 보낼 본문이 없다. */
            if(off >= end)
                break;

            if(text_type == MD_TEXT_CODE || text_type == MD_TEXT_LATEXMATH) {
                MD_ASSERT(ISANYOF2_(mark->ch, '`', '$')  &&  (mark->flags & MD_MARK_CLOSER));

                /* 인라인 코드 안에서는 줄 끝의 공백도 출력해야 한다. */
                tmp = off;
                while(off < ctx->size  &&  ISBLANK(off))
                    off++;
                if(off > tmp)
                    MD_TEXT(text_type, STR(tmp), off-tmp);

                /* 인라인 코드 내부의 줄바꿈은 공백 한 칸으로 바꾼다. 닫는 백틱 바로
                 * 앞에서 이미 잘라 낸 줄바꿈은 다시 넣지 않는다. */
                if(off < mark->beg  &&  ISNEWLINE(off))
                    MD_TEXT(text_type, _T(" "), 1);
            } else if(text_type == MD_TEXT_HTML) {
                /* HTML 안에서는 줄 끝 공백과 줄바꿈을 그대로 보낸다. */
                tmp = off;
                while(tmp < end  &&  ISBLANK(tmp))
                    tmp++;
                if(tmp > off)
                    MD_TEXT(MD_TEXT_HTML, STR(off), tmp - off);
                MD_TEXT(MD_TEXT_HTML, _T("\n"), 1);
            } else {
                /* 일반 줄바꿈과 강제 줄바꿈을 구분해 알린다. */
                MD_TEXTTYPE break_type = MD_TEXT_SOFTBR;

                if(text_type == MD_TEXT_NORMAL) {
                    if(enforce_hardbreak  ||  (ctx->parser.flags & MD_FLAG_HARD_SOFT_BREAKS)) {
                        break_type = MD_TEXT_BR;
                    } else {
                        while(off < ctx->size  &&  ISBLANK(off))
                            off++;
                        if(off >= line->end + 2  &&  CH(off-2) == _T(' ')  &&  CH(off-1) == _T(' ')  &&  ISNEWLINE(off))
                            break_type = MD_TEXT_BR;
                    }
                }

                MD_TEXT(break_type, _T("\n"), 1);
            }

            /* 다음 줄의 본문으로 이동한다. */
            line++;
            off = MAX(off, line->beg);

            enforce_hardbreak = 0;
        }
    }

abort:
    return ret;
}


/******************************
 *** 표의 열 정렬과 셀 처리 ***
 ******************************/

/* 구분 행의 하이픈 양옆에 콜론이 붙은 위치로 열별 정렬을 결정한다. */
static void
md_analyze_table_alignment(MD_CTX* ctx, OFF beg, OFF end, MD_ALIGN* align, int n_align)
{
    static const MD_ALIGN align_map[] = { MD_ALIGN_DEFAULT, MD_ALIGN_LEFT, MD_ALIGN_RIGHT, MD_ALIGN_CENTER };
    OFF off = beg;

    while(n_align > 0) {
        int index = 0;  /* align_map에 기록할 열 번호 */

        while(off < end  &&  CH(off) != _T('-'))
            off++;
        if(off > beg  &&  CH(off-1) == _T(':'))
            index |= 1;
        while(off < end  &&  CH(off) == _T('-'))
            off++;
        if(off < end  &&  CH(off) == _T(':'))
            index |= 2;

        *align = align_map[index];
        align++;
        n_align--;
    }

}

/* 셀 안에서도 일반 블록의 인라인 처리 함수를 재사용한다. */
static int md_process_normal_block_contents(MD_CTX* ctx, const MD_LINE* lines, MD_SIZE n_lines);

/* 셀의 양 끝 공백을 정리하고 제목 셀 또는 본문 셀 안에서 인라인 요소를 처리한다. */
static int
md_process_table_cell(MD_CTX* ctx, MD_BLOCKTYPE cell_type, MD_ALIGN align, OFF beg, OFF end)
{
    MD_LINE line;
    MD_BLOCK_TD_DETAIL det;
    int ret = 0;

    while(beg < end  &&  ISWHITESPACE(beg))
        beg++;
    while(end > beg  &&  ISWHITESPACE(end-1))
        end--;

    det.align = align;
    line.beg = beg;
    line.end = end;

    MD_ENTER_BLOCK(cell_type, &det);
    MD_CHECK(md_process_normal_block_contents(ctx, &line, 1));
    MD_LEAVE_BLOCK(cell_type, &det);

abort:
    return ret;
}

/* 한 줄을 셀로 나누고 표의 열 수에 맞춰 왼쪽부터 콜백을 호출한다. */
static int
md_process_table_row(MD_CTX* ctx, MD_BLOCKTYPE cell_type, OFF beg, OFF end,
                     const MD_ALIGN* align, int col_count)
{
    MD_LINE line;
    OFF* cell_begs = NULL;
    int i, j, k, n;
    int ret = 0;
    MD_MARK* mark = NULL;

    line.beg = beg;
    line.end = end;

    /* 세로줄 중 실제로 셀을 구분하는 경계만 찾는다. */
    MD_CHECK(md_analyze_inlines(ctx, &line, 1, true));

    /* 각 셀의 인라인을 분석할 때 ctx->marks를 덮어쓰므로 경계 위치를 먼저 별도 버퍼에
     * 복사한다. */
    n = ctx->n_table_cell_boundaries + 2;
    cell_begs = (OFF*) malloc(n * sizeof(OFF));
    if(cell_begs == NULL) {
        MD_LOG("malloc() failed.");
        ret = -1;
        goto abort;
    }
    j = 0;

    /* 행 맨 앞의 세로줄은 생략할 수 있다. */
    if(ctx->table_cell_boundaries_head < 0  ||
       ctx->marks[ctx->table_cell_boundaries_head].beg > beg)
        cell_begs[j++] = beg;
    for(i = ctx->table_cell_boundaries_head; i >= 0; i = ctx->marks[i].next) {
        mark = &ctx->marks[i];
        for(k = 0; k < (int)(mark->end - mark->beg); k++)
            cell_begs[j++] = mark->beg + k + 1;
    }
    if(mark == NULL || mark->end < end)
        cell_begs[j++] = end+1;

    /* 정해진 열 수만큼 셀을 처리한다. */
    MD_ENTER_BLOCK(MD_BLOCK_TR, NULL);
    for(i = 0; i < j-1 && i < col_count; i++)
        MD_CHECK(md_process_table_cell(ctx, cell_type, align[i], cell_begs[i], cell_begs[i+1]-1));
    /* 열이 모자란 행은 빈 셀을 추가해 다른 행과 너비를 맞춘다. */
    while(i < col_count)
        MD_CHECK(md_process_table_cell(ctx, cell_type, align[i++], 0, 0));
    MD_LEAVE_BLOCK(MD_BLOCK_TR, NULL);

abort:
    free(cell_begs);

    ctx->table_cell_boundaries_head = -1;
    ctx->table_cell_boundaries_tail = -1;

    return ret;
}

/* 표의 첫 줄은 머리글, 둘째 줄은 정렬 정보로 사용하고 이후의 행을 본문으로 보낸다. */
static int
md_process_table_block_contents(MD_CTX* ctx, int col_count, const MD_LINE* lines, MD_SIZE n_lines)
{
    MD_ALIGN* align;
    MD_SIZE line_index;
    int ret = 0;

    /* 머리글과 그 밑줄이 있어야 하므로 최소 두 줄이 필요하다. */
    MD_ASSERT(n_lines >= 2);

    align = malloc(col_count * sizeof(MD_ALIGN));
    if(align == NULL) {
        MD_LOG("malloc() failed.");
        ret = -1;
        goto abort;
    }

    md_analyze_table_alignment(ctx, lines[1].beg, lines[1].end, align, col_count);

    MD_ENTER_BLOCK(MD_BLOCK_THEAD, NULL);
    MD_CHECK(md_process_table_row(ctx, MD_BLOCK_TH,
                        lines[0].beg, lines[0].end, align, col_count));
    MD_LEAVE_BLOCK(MD_BLOCK_THEAD, NULL);

    if(n_lines > 2) {
        MD_ENTER_BLOCK(MD_BLOCK_TBODY, NULL);
        for(line_index = 2; line_index < n_lines; line_index++) {
            MD_CHECK(md_process_table_row(ctx, MD_BLOCK_TD,
                     lines[line_index].beg, lines[line_index].end, align, col_count));
        }
        MD_LEAVE_BLOCK(MD_BLOCK_TBODY, NULL);
    }

abort:
    free(align);
    return ret;
}


/***************************************
 *** 저장한 블록을 순서대로 처리하기 ***
 ***************************************/

#define MD_BLOCK_CONTAINER_OPENER   0x01
#define MD_BLOCK_CONTAINER_CLOSER   0x02
#define MD_BLOCK_CONTAINER          (MD_BLOCK_CONTAINER_OPENER | MD_BLOCK_CONTAINER_CLOSER)
#define MD_BLOCK_LOOSE_LIST         0x04
#define MD_BLOCK_SETEXT_HEADER      0x08

struct MD_BLOCK_tag {
    MD_BLOCKTYPE type  :  8;
    unsigned flags     :  8;

    /* data의 의미는 블록 종류에 따라 달라진다.
     * 제목은 수준(1~6), 코드는 울타리 유무, 목록 항목은 할 일 표시 문자(없으면 0)를
     * 담는다. 표는 열 수, 알림 블록은 알림 종류를 담는다. */
    unsigned data      : 16;

    /* 말단 블록은 뒤따르는 줄의 개수를 담는다. 목록 항목은 할 일 표시의 원문 위치, 순서
     * 있는 목록은 시작 번호로 이 필드를 재사용한다. */
    MD_SIZE n_lines;
};

/* 줄을 읽는 동안 열려 있는 컨테이너 하나의 상태다. 목록은 기호의 들여쓰기와 본문이
 * 시작되는 들여쓰기를 따로 기억한다. */
struct MD_CONTAINER_tag {
    CHAR ch;
    unsigned is_loose           : 1;
    unsigned is_task            : 1;
    unsigned is_admonition      : 1;
    unsigned admonition_type    : 3;
    unsigned start;
    unsigned mark_indent;
    unsigned contents_indent;
    OFF block_byte_off;
    int li_block_byte_end;     /* 현재 목록 항목의 시작 레코드 바로 다음 바이트 */
    unsigned li_has_content    : 1;
    OFF task_mark_off;
};


/* 일반 본문은 마크를 분석한 뒤 그 결과를 따라 인라인 콜백을 호출한다. */
static int
md_process_normal_block_contents(MD_CTX* ctx, const MD_LINE* lines, MD_SIZE n_lines)
{
    int i;
    int ret;

    MD_CHECK(md_analyze_inlines(ctx, lines, n_lines, false));
    MD_CHECK(md_process_inlines(ctx, lines, n_lines));

abort:
    /* 더미 마크에 보관했던 임시 메모리를 모두 해제한다. */
    for(i = ctx->ptr_stack.top; i >= 0; i = ctx->marks[i].next)
        free(md_mark_get_ptr(ctx, i));
    ctx->ptr_stack.top = -1;

    return ret;
}

/* 코드와 HTML은 인라인 분석을 생략하고 각 줄의 들여쓰기와 본문을 재현한다. */
static int
md_process_verbatim_block_contents(MD_CTX* ctx, MD_TEXTTYPE text_type, const MD_VERBATIMLINE* lines, MD_SIZE n_lines)
{
    static const CHAR indent_chunk_str[] = _T("                ");
    static const SZ indent_chunk_size = SIZEOF_ARRAY(indent_chunk_str) - 1;

    MD_SIZE line_index;
    int ret = 0;

    for(line_index = 0; line_index < n_lines; line_index++) {
        const MD_VERBATIMLINE* line = &lines[line_index];
        int indent = line->indent;

        MD_ASSERT(indent >= 0);

        /* 원문에서 따로 떼어 둔 들여쓰기 칸을 출력한다. */
        while(indent > (int) indent_chunk_size) {
            MD_TEXT(text_type, indent_chunk_str, indent_chunk_size);
            indent -= indent_chunk_size;
        }
        if(indent > 0)
            MD_TEXT(text_type, indent_chunk_str, indent);

        /* 줄의 본문을 이어서 출력한다. */
        MD_TEXT_INSECURE(text_type, STR(line->beg), line->end - line->beg);

        /* 줄마다 끝에 줄바꿈을 하나 보낸다. */
        MD_TEXT(text_type, _T("\n"), 1);
    }

abort:
    return ret;
}

/* 원문을 보존한 줄이 공백만으로 이루어졌는지 확인한다. */
static int
md_is_verbatim_line_blank(MD_CTX* ctx, const MD_VERBATIMLINE* line)
{
    OFF off = line->beg;

    while(off < line->end  &&  ISBLANK(off))
        off++;
    return (off == line->end);
}

/* 울타리 코드와 들여쓰기 코드에서 실제로 출력할 줄 범위를 고른다. */
static int
md_process_code_block_contents(MD_CTX* ctx, int is_fenced, const MD_VERBATIMLINE* lines, MD_SIZE n_lines)
{
    if(is_fenced) {
        /* 여는 울타리는 본문에서 뺀다. 닫는 울타리는 md_analyze_line()에서 이미
         * 제외했다. */
        lines++;
        n_lines--;
    } else {
        /* 들여쓰기 코드의 앞뒤에 붙은 빈 줄만 제거한다. */
        while(n_lines > 0  &&  md_is_verbatim_line_blank(ctx, &lines[0])) {
            lines++;
            n_lines--;
        }
        while(n_lines > 0  &&  md_is_verbatim_line_blank(ctx, &lines[n_lines-1])) {
            n_lines--;
        }
    }

    if(n_lines == 0)
        return 0;

    return md_process_verbatim_block_contents(ctx, MD_TEXT_CODE, lines, n_lines);
}

/* 여는 울타리 뒤의 설명 전체와 그중 언어 이름에 해당하는 첫 단어를 나눠 둔다. */
static int
md_setup_fenced_code_detail(MD_CTX* ctx, const MD_BLOCK* block, MD_BLOCK_CODE_DETAIL* det,
                            MD_ATTRIBUTE_BUILD* info_build, MD_ATTRIBUTE_BUILD* lang_build)
{
    const MD_VERBATIMLINE* fence_line = (const MD_VERBATIMLINE*)(block + 1);
    OFF beg = fence_line->beg;
    OFF end = fence_line->end;
    OFF lang_end;
    CHAR fence_ch = CH(fence_line->beg);
    int ret = 0;

    /* 여는 울타리를 건너뛴다. */
    while(beg < ctx->size  &&  CH(beg) == fence_ch)
        beg++;
    /* 설명 앞의 공백을 뺀다. */
    while(beg < ctx->size  &&  CH(beg) == _T(' '))
        beg++;

    /* 설명 뒤의 공백도 뺀다. */
    while(end > beg  &&  CH(end-1) == _T(' '))
        end--;

    /* 설명 전체를 info로 전달한다. */
    MD_CHECK(md_build_attribute(ctx, STR(beg), end - beg, 0, &det->info, info_build));

    /* 첫 공백 전까지를 언어 이름 lang으로 따로 전달한다. */
    lang_end = beg;
    while(lang_end < end  &&  !ISWHITESPACE(lang_end))
        lang_end++;
    MD_CHECK(md_build_attribute(ctx, STR(beg), lang_end - beg, 0, &det->lang, lang_build));

    det->fence_char = fence_ch;

abort:
    return ret;
}

/* 자식 블록이 없는 블록을 처리한다. 종류별 상세 정보를 준비하고 시작과 종료 콜백
 * 사이에서 본문을 전달한다. */
static int
md_process_leaf_block(MD_CTX* ctx, MD_BLOCK* block)
{
    union {
        MD_BLOCK_H_DETAIL header;
        MD_BLOCK_CODE_DETAIL code;
        MD_BLOCK_TABLE_DETAIL table;
        MD_BLOCK_BLANK_DETAIL blank;
    } det;
    MD_ATTRIBUTE_BUILD info_build = { 0 };
    MD_ATTRIBUTE_BUILD lang_build = { 0 };
    int is_in_tight_list;
    int clean_fence_code_detail = false;
    int ret = 0;

    /* 큰 표에서 비어 있는 칸을 모두 만들면 짧은 입력으로도 출력량이 급격히 늘 수 있다.
     * 내용이 지나치게 적은 표는 일반 텍스트로 처리한다. */
    if(block->type == MD_BLOCK_TABLE) {
        unsigned n_cols = block->data;
        unsigned n_rows = block->n_lines;

        if(n_cols > 32  &&  n_rows > 4096 / n_cols) {
            const MD_LINE* lines = (const MD_LINE*)(block + 1);
            SZ table_input_size = n_rows;
            unsigned i;

            for(i = 0; i < n_rows; i++)
                table_input_size += lines[i].end - lines[i].beg;

            if(table_input_size / n_cols < n_rows / 4) {
                /* 원문의 문자 수가 생성할 셀 개수의 4분의 1보다 적은지 검사한다. */
                MD_LOG("Suppressing too sparse table "
                       "(see https://github.com/mity/md4c/issues/345)");
                block->type = MD_BLOCK_P;
            }
        }
    }

    memset(&det, 0, sizeof(det));

    if(ctx->n_containers == 0)
        is_in_tight_list = false;
    else
        is_in_tight_list = !ctx->containers[ctx->n_containers-1].is_loose;

    switch(block->type) {
        case MD_BLOCK_H:
            det.header.level = block->data;
            break;

        case MD_BLOCK_CODE:
            /* 울타리가 있는 코드라면 설명 문자열을 준비한다. */
            if(block->data != 0) {
                memset(&det.code, 0, sizeof(MD_BLOCK_CODE_DETAIL));
                clean_fence_code_detail = true;
                MD_CHECK(md_setup_fenced_code_detail(ctx, block, &det.code, &info_build, &lang_build));
            }
            break;

        case MD_BLOCK_TABLE:
            det.table.col_count = block->data;
            det.table.head_row_count = 1;
            det.table.body_row_count = block->n_lines - 2;
            break;

        case MD_BLOCK_BLANK:
            det.blank.line_count = block->data;
            break;

        default:
            /* 별도로 준비할 속성이 없다. */
            break;
    }

    if(!is_in_tight_list  ||  block->type != MD_BLOCK_P)
        MD_ENTER_BLOCK(block->type, (void*) &det);

    /* 블록 종류에 따라 본문 처리 방법을 고른다. */
    switch(block->type) {
        case MD_BLOCK_HR:
        case MD_BLOCK_BLANK:
            /* 본문이 없는 블록이다. */
            break;

        case MD_BLOCK_CODE:
            MD_CHECK(md_process_code_block_contents(ctx, (block->data != 0),
                            (const MD_VERBATIMLINE*)(block + 1), block->n_lines));
            break;

        case MD_BLOCK_HTML:
            MD_CHECK(md_process_verbatim_block_contents(ctx, MD_TEXT_HTML,
                            (const MD_VERBATIMLINE*)(block + 1), block->n_lines));
            break;

        case MD_BLOCK_TABLE:
            MD_CHECK(md_process_table_block_contents(ctx, block->data,
                            (const MD_LINE*)(block + 1), block->n_lines));
            break;

        default:
            MD_CHECK(md_process_normal_block_contents(ctx,
                            (const MD_LINE*)(block + 1), block->n_lines));
            break;
    }

    if(!is_in_tight_list  ||  block->type != MD_BLOCK_P)
        MD_LEAVE_BLOCK(block->type, (void*) &det);

abort:
    if(clean_fence_code_detail) {
        md_free_attribute(ctx, &info_build);
        md_free_attribute(ctx, &lang_build);
    }
    return ret;
}

static const MD_CHAR* MD_ADMONITION_TAGS[] = { _T("note"), _T("tip"), _T("important"), _T("warning"), _T("caution") };

/* 블록과 줄 정보를 저장한 바이트 배열을 앞에서부터 읽어 문서의 중첩 순서대로 콜백을
 * 호출한다. */
static int
md_process_all_blocks(MD_CTX* ctx)
{
    MD_TEXTTYPE adm_substr_types[1] = { MD_TEXT_NORMAL };
    MD_OFFSET adm_substr_offsets[2];
    int byte_off = 0;
    int ret = 0;

    /* 목록 판별에 썼던 컨테이너 배열로 이제 각 목록이 느슨한지 추적한다. 앞 단계에서
     * 가장 깊은 중첩까지 담았으므로 공간이 충분하다. */
    ctx->n_containers = 0;

    while(byte_off < ctx->n_block_bytes) {
        MD_BLOCK* block = (MD_BLOCK*)((char*)ctx->block_bytes + byte_off);
        union {
            MD_BLOCK_UL_DETAIL ul;
            MD_BLOCK_OL_DETAIL ol;
            MD_BLOCK_LI_DETAIL li;
            MD_BLOCK_ADMONITION_DETAIL adm;
        } det;

        switch(block->type) {
            case MD_BLOCK_UL:
                det.ul.is_tight = (block->flags & MD_BLOCK_LOOSE_LIST) ? false : true;
                det.ul.mark = (CHAR) block->data;
                break;

            case MD_BLOCK_OL:
                det.ol.start = block->n_lines;
                det.ol.is_tight = (block->flags & MD_BLOCK_LOOSE_LIST) ? false : true;
                det.ol.mark_delimiter = (CHAR) block->data;
                break;

            case MD_BLOCK_LI:
                det.li.is_task = (block->data != 0);
                det.li.task_mark = (CHAR) block->data;
                det.li.task_mark_offset = (OFF) block->n_lines;
                break;

            case MD_BLOCK_ADMONITION:
                adm_substr_offsets[0] = 0;
                adm_substr_offsets[1] = (unsigned) md_strlen(MD_ADMONITION_TAGS[block->data]);

                det.adm.type.text = MD_ADMONITION_TAGS[block->data];
                det.adm.type.size = adm_substr_offsets[1];
                det.adm.type.substr_types = adm_substr_types;
                det.adm.type.substr_offsets = adm_substr_offsets;
                break;

            default:
                /* 추가로 처리할 정보가 없다. */
                break;
        }

        if(block->flags & MD_BLOCK_CONTAINER) {
            if(block->flags & MD_BLOCK_CONTAINER_CLOSER) {
                MD_LEAVE_BLOCK(block->type, &det);

                if(block->type == MD_BLOCK_UL || block->type == MD_BLOCK_OL ||
                   block->type == MD_BLOCK_QUOTE || block->type == MD_BLOCK_ADMONITION)
                    ctx->n_containers--;
            }

            if(block->flags & MD_BLOCK_CONTAINER_OPENER) {
                MD_ENTER_BLOCK(block->type, &det);

                if(block->type == MD_BLOCK_UL || block->type == MD_BLOCK_OL) {
                    ctx->containers[ctx->n_containers].is_loose = (block->flags & MD_BLOCK_LOOSE_LIST) ? true : false;
                    ctx->n_containers++;
                } else if(block->type == MD_BLOCK_QUOTE  ||  block->type == MD_BLOCK_ADMONITION) {
                    /* 촘촘한 목록 안이더라도 인용문 내부의 문단에는 <p>가 붙도록 한다. */
                    ctx->containers[ctx->n_containers].is_loose = true;
                    ctx->n_containers++;
                }
            }
        } else {
            MD_CHECK(md_process_leaf_block(ctx, block));

            if(block->type == MD_BLOCK_CODE || block->type == MD_BLOCK_HTML)
                byte_off += block->n_lines * sizeof(MD_VERBATIMLINE);
            else
                byte_off += block->n_lines * sizeof(MD_LINE);
        }

        byte_off += sizeof(MD_BLOCK);
    }

    ctx->n_block_bytes = 0;

abort:
    return ret;
}


/*******************************
 *** 줄을 모아 블록 구성하기 ***
 *******************************/

/* 블록 또는 줄 레코드를 바이트 배열 끝에 덧붙일 공간을 확보한다. */
static void*
md_push_block_bytes(MD_CTX* ctx, int n_bytes)
{
    void* ptr;

    if(ctx->n_block_bytes + n_bytes > ctx->alloc_block_bytes) {
        void* new_block_bytes;

        ctx->alloc_block_bytes = (ctx->alloc_block_bytes > 0
                ? ctx->alloc_block_bytes + ctx->alloc_block_bytes / 2
                : 512);
        new_block_bytes = realloc(ctx->block_bytes, ctx->alloc_block_bytes);
        if(new_block_bytes == NULL) {
            MD_LOG("realloc() failed.");
            return NULL;
        }

        /* 재할당으로 배열 주소가 바뀌면 저장해 둔 상대 위치로 current_block을 복구한다. */
        if(ctx->current_block != NULL) {
            OFF off_current_block = (OFF) ((char*) ctx->current_block - (char*) ctx->block_bytes);
            ctx->current_block = (MD_BLOCK*) ((char*) new_block_bytes + off_current_block);
        }

        ctx->block_bytes = new_block_bytes;
    }

    ptr = (char*)ctx->block_bytes + ctx->n_block_bytes;
    ctx->n_block_bytes += n_bytes;
    return ptr;
}

/* 첫 줄의 유형과 부가 정보를 바탕으로 새 말단 블록의 헤더를 기록한다. */
static int
md_start_new_block(MD_CTX* ctx, const MD_LINE_ANALYSIS* line)
{
    MD_BLOCK* block;

    MD_ASSERT(ctx->current_block == NULL);

    block = (MD_BLOCK*) md_push_block_bytes(ctx, sizeof(MD_BLOCK));
    if(block == NULL)
        return -1;

    switch(line->type) {
        case MD_LINE_HR:
            block->type = MD_BLOCK_HR;
            break;

        case MD_LINE_ATXHEADER:
        case MD_LINE_SETEXTHEADER:
            block->type = MD_BLOCK_H;
            break;

        case MD_LINE_FENCEDCODE:
        case MD_LINE_INDENTEDCODE:
            block->type = MD_BLOCK_CODE;
            break;

        case MD_LINE_TEXT:
            block->type = MD_BLOCK_P;
            break;

        case MD_LINE_HTML:
            block->type = MD_BLOCK_HTML;
            break;

        case MD_LINE_BLANK:
        case MD_LINE_SETEXTUNDERLINE:
        case MD_LINE_TABLEUNDERLINE:
        default:
            MD_UNREACHABLE();
            break;
    }

    block->flags = 0;
    block->data = line->data;
    block->n_lines = 0;

    ctx->current_block = block;
    return 0;
}

/* 정의를 떼어 낸 뒤 남은 줄을 다시 판정할 때 쓸 함수다. */
static int md_is_hr_line(MD_CTX* ctx, OFF beg, OFF* p_end, OFF* p_killer);

/* 텍스트 블록 맨 앞에서 연속된 참조 링크와 각주 정의를 꺼내 별도로 저장한다. 이 줄들은
 * 본문으로 출력하지 않는다. */
static int
md_consume_link_reference_definitions(MD_CTX* ctx)
{
    MD_LINE* lines = (MD_LINE*) (ctx->current_block + 1);
    MD_SIZE n_lines = ctx->current_block->n_lines;
    MD_SIZE n = 0;
    bool inject_hr = false;
    OFF ignored;

    while(n < n_lines) {
        int n_consumed = 0;

        /* 각주 옵션이 켜졌다면 '[^'를 일반 링크 정의가 먼저 가져가지 않게 각주부터
         * 검사한다. */
        if((ctx->parser.flags & MD_FLAG_FOOTNOTES)  &&
           lines[n].beg + 1 < ctx->size  &&
           CH(lines[n].beg) == _T('[')  &&  CH(lines[n].beg + 1) == _T('^'))
        {
            n_consumed = md_is_footnote_definition(ctx, lines + n, n_lines - n);
            if(n_consumed < 0)
                return -1;
        }

        if(n_consumed == 0) {
            n_consumed = md_is_link_reference_definition(ctx, lines + n, n_lines - n);
            if(n_consumed < 0)
                return -1;
        }

        if(n_consumed == 0)
            break;

        n += n_consumed;
    }

    /* 정의가 하나도 없으면 블록을 그대로 둔다. */
    if(n == 0)
        return 0;

    /* 정의를 빼고 나면 첫 줄의 '---'가 제목 밑줄이 아닌 가로 구분선일 수 있다. 이슈 #414
     * 참고. */
    if(n < n_lines  &&  md_is_hr_line(ctx, lines[n].beg, &ignored, &ignored)) {
        inject_hr = true;
        n++;    /* 아래에서 이 줄도 제거한다. */
    }

    if(n == n_lines) {
        /* 남은 본문이 없으므로 블록 전체를 되돌린다. */
        ctx->n_block_bytes -= n_lines * sizeof(MD_LINE);
        ctx->n_block_bytes -= sizeof(MD_BLOCK);
        ctx->current_block = NULL;
    } else {
        /* 앞에서 소비한 줄만 제거하고 남은 줄을 앞으로 옮긴다. */
        memmove(lines, lines + n, (n_lines - n) * sizeof(MD_LINE));
        ctx->current_block->n_lines -= n;
        ctx->n_block_bytes -= n * sizeof(MD_LINE);
    }

    if(inject_hr) {
        MD_BLOCK* hr_block;

        hr_block = md_push_block_bytes(ctx, sizeof(MD_BLOCK));
        if(hr_block == NULL)
            return -1;

        if(ctx->current_block != NULL) {
            memmove(ctx->current_block + 1, ctx->current_block,
                    (sizeof(MD_BLOCK) + ctx->current_block->n_lines * sizeof(MD_LINE)));
            hr_block = ctx->current_block;
            ctx->current_block++;
        }

        memset(hr_block, 0, sizeof(MD_BLOCK));
        hr_block->type = MD_BLOCK_HR;
    }

    return 0;
}

/* 현재 블록을 마감하면서 여러 줄을 함께 봐야 판별할 수 있는 참조 정의와 제목을 확정한다. */
static int
md_end_current_block(MD_CTX* ctx)
{
    int ret = 0;

    if(ctx->current_block == NULL)
        return ret;

    /* 참조 정의는 여러 줄에 걸칠 수 있어 한 줄씩 분석하는 단계에서는 확정할 수 없다. */
    if(ctx->current_block->type == MD_BLOCK_P  ||
       (ctx->current_block->type == MD_BLOCK_H  &&  (ctx->current_block->flags & MD_BLOCK_SETEXT_HEADER)))
    {
        MD_LINE* lines = (MD_LINE*) (ctx->current_block + 1);
        if(lines[0].beg < ctx->size  &&  CH(lines[0].beg) == _T('[')) {
            MD_CHECK(md_consume_link_reference_definitions(ctx));
            if(ctx->current_block == NULL)
                return ret;
        }
    }

    if(ctx->current_block->type == MD_BLOCK_H  &&  (ctx->current_block->flags & MD_BLOCK_SETEXT_HEADER)) {
        MD_SIZE n_lines = ctx->current_block->n_lines;

        if(n_lines > 1) {
            /* 제목의 밑줄 자체는 본문에 넣지 않는다. */
            ctx->current_block->n_lines--;
            ctx->n_block_bytes -= sizeof(MD_LINE);
        } else {
            /* 정의를 빼고 밑줄만 남았다면 일반 문단을 시작하는 줄로 보존한다. */
            ctx->current_block->type = MD_BLOCK_P;
            return 0;
        }
    }

    /* 이제 작성 중인 블록은 없다. */
    ctx->current_block = NULL;

abort:
    return ret;
}

/* 일반 줄은 본문 범위만, 코드와 HTML은 복원할 들여쓰기까지 블록 뒤에 추가한다. */
static int
md_add_line_into_current_block(MD_CTX* ctx, const MD_LINE_ANALYSIS* analysis)
{
    MD_ASSERT(ctx->current_block != NULL);

    if(ctx->current_block->type == MD_BLOCK_CODE || ctx->current_block->type == MD_BLOCK_HTML) {
        MD_VERBATIMLINE* line;

        line = (MD_VERBATIMLINE*) md_push_block_bytes(ctx, sizeof(MD_VERBATIMLINE));
        if(line == NULL)
            return -1;

        line->indent = analysis->indent;
        line->beg = analysis->beg;
        line->end = analysis->end;
    } else {
        MD_LINE* line;

        line = (MD_LINE*) md_push_block_bytes(ctx, sizeof(MD_LINE));
        if(line == NULL)
            return -1;

        line->beg = analysis->beg;
        line->end = analysis->end;
    }
    ctx->current_block->n_lines++;

    return 0;
}

/* 빈 줄 보존 옵션이 켜졌다면 그동안 모은 빈 줄 수를 별도의 블록으로 기록한다. */
static int
md_flush_blank_lines(MD_CTX* ctx)
{
    MD_BLOCK* block;

    if(ctx->n_blank_lines == 0)
        return 0;

    block = (MD_BLOCK*) md_push_block_bytes(ctx, sizeof(MD_BLOCK));
    if(block == NULL)
        return -1;

    block->type = MD_BLOCK_BLANK;
    block->flags = 0;
    block->data = ctx->n_blank_lines;
    block->n_lines = 0;

    ctx->n_blank_lines = 0;
    return 0;
}

/* 컨테이너에 들어가거나 나오는 위치에 해당 블록 레코드를 남긴다. */
static int
md_push_container_bytes(MD_CTX* ctx, MD_BLOCKTYPE type, unsigned start,
                        unsigned data, unsigned flags)
{
    MD_BLOCK* block;
    int ret = 0;

    MD_CHECK(md_flush_blank_lines(ctx));
    MD_CHECK(md_end_current_block(ctx));

    block = (MD_BLOCK*) md_push_block_bytes(ctx, sizeof(MD_BLOCK));
    if(block == NULL)
        return -1;

    block->type = type;
    block->flags = flags;
    block->data = data;
    block->n_lines = start;

abort:
    return ret;
}



/**********************************
 *** 줄의 유형과 블록 경계 판정 ***
 **********************************/

/* 같은 기호가 세 개 이상 이어지는 가로 구분선인지 검사한다. 기호 사이에는 공백이 올 수
 * 있다. */
static int
md_is_hr_line(MD_CTX* ctx, OFF beg, OFF* p_end, OFF* p_killer)
{
    OFF off = beg + 1;
    int n = 1;

    if(!ISANYOF(beg, _T("-_*")))
        return false;

    while(off < ctx->size  &&  (CH(off) == CH(beg) || CH(off) == _T(' ') || CH(off) == _T('\t'))) {
        if(CH(off) == CH(beg))
            n++;
        off++;
    }

    if(n < 3) {
        *p_killer = off;
        return false;
    }

    /* 구분 기호와 공백 외의 글자가 있으면 구분선이 아니다. */
    if(off < ctx->size  &&  !ISNEWLINE(off)) {
        *p_killer = off;
        return false;
    }

    *p_end = off;
    return true;
}

/* 줄 앞의 '#' 개수와 뒤따르는 공백을 검사해 ATX 제목의 수준을 구한다. */
static int
md_is_atxheader_line(MD_CTX* ctx, OFF beg, OFF* p_beg, OFF* p_end, unsigned* p_level)
{
    int n;
    OFF off = beg + 1;

    while(off < ctx->size  &&  CH(off) == _T('#')  &&  off - beg < 7)
        off++;
    n = off - beg;

    if(n > 6)
        return false;
    *p_level = n;

    if(!(ctx->parser.flags & MD_FLAG_PERMISSIVEATXHEADERS)  &&  off < ctx->size  &&
       !ISBLANK(off)  &&  !ISNEWLINE(off))
        return false;

    while(off < ctx->size  &&  ISBLANK(off))
        off++;
    *p_beg = off;
    *p_end = off;
    return true;
}

/* '=' 또는 '-'로 이루어진 줄이 앞 문단을 Setext 형식의 제목으로 바꾸는지 확인한다. */
static int
md_is_setext_underline(MD_CTX* ctx, OFF beg, OFF* p_end, unsigned* p_level)
{
    OFF off = beg + 1;

    while(off < ctx->size  &&  CH(off) == CH(beg))
        off++;

    /* 뒤에는 공백이나 탭이 올 수 있다. */
    while(off < ctx->size  &&  ISBLANK(off))
        off++;

    /* 그 밖의 문자가 남으면 밑줄이 아니다. */
    if(off < ctx->size  &&  !ISNEWLINE(off))
        return false;

    *p_level = (CH(beg) == _T('=') ? 1 : 2);
    *p_end = off;
    return true;
}

/* 표 머리글 아래의 구분 행을 확인하면서 열 수를 센다. */
static int
md_is_table_underline(MD_CTX* ctx, OFF beg, OFF* p_end, unsigned* p_col_count)
{
    OFF off = beg;
    int found_pipe = false;
    unsigned col_count = 0;

    if(off < ctx->size  &&  CH(off) == _T('|')) {
        found_pipe = true;
        off++;
        while(off < ctx->size  &&  ISWHITESPACE(off))
            off++;
    }

    while(1) {
        int delimited = false;

        /* 하이픈 양쪽에 선택적으로 콜론이 오는 한 열의 정렬 표시를 읽는다. */
        if(off < ctx->size  &&  CH(off) == _T(':'))
            off++;
        if(off >= ctx->size  ||  CH(off) != _T('-'))
            return false;
        while(off < ctx->size  &&  CH(off) == _T('-'))
            off++;
        if(off < ctx->size  &&  CH(off) == _T(':'))
            off++;

        col_count++;

        /* 열 사이에 세로줄이 필요하다. 줄 끝에서는 생략할 수 있다. */
        while(off < ctx->size  &&  ISWHITESPACE(off))
            off++;
        if(off < ctx->size  &&  CH(off) == _T('|')) {
            delimited = true;
            found_pipe =  true;
            off++;
            while(off < ctx->size  &&  ISWHITESPACE(off))
                off++;
        }

        /* 구분 행 전체가 규칙에 맞아야 표로 인정한다. */
        if(off >= ctx->size  ||  ISNEWLINE(off))
            break;

        if(!delimited)
            return false;
    }

    if(!found_pipe)
        return false;

    *p_end = off;
    *p_col_count = col_count;
    return true;
}

/* 코드 블록을 여는 기호의 종류와 길이, 뒤의 설명 문자열을 검사한다. */
static int
md_is_opening_code_fence(MD_CTX* ctx, OFF beg, OFF* p_end)
{
    OFF off = beg;

    while(off < ctx->size && CH(off) == CH(beg))
        off++;

    /* 같은 기호가 세 개 이상 있어야 한다. */
    if(off - beg < 3)
        return false;

    ctx->code_fence_length = off - beg;

    /* 울타리 뒤의 공백을 건너뛴다. */
    while(off < ctx->size  &&  CH(off) == _T(' '))
        off++;

    /* 울타리 뒤에는 설명이 올 수 있다. */
    while(off < ctx->size  &&  !ISNEWLINE(off)) {
        /* 백틱으로 연 울타리의 설명에는 백틱을 허용하지 않는다. */
        if(CH(beg) == _T('`')  &&  CH(off) == _T('`'))
            return false;
        off++;
    }

    *p_end = off;
    return true;
}

/* 현재 울타리 코드 블록을 닫는 줄인지 확인한다. */
static int
md_is_closing_code_fence(MD_CTX* ctx, CHAR ch, OFF beg, OFF* p_end)
{
    OFF off = beg;
    int ret = false;

    /* 여는 쪽과 같은 기호를 적어도 같은 개수만큼 써야 한다. */
    while(off < ctx->size  &&  CH(off) == ch)
        off++;
    if(off - beg < ctx->code_fence_length)
        goto out;

    /* 닫는 울타리 뒤의 공백은 허용한다. */
    while(off < ctx->size  &&  ISANYOF2(off, _T(' '), _T('\t')))
        off++;

    /* 공백 외에 다른 내용이 있으면 코드 본문으로 남긴다. */
    if(off < ctx->size  &&  !ISNEWLINE(off))
        goto out;

    ret = true;

out:
    /* 닫는 줄이 아니어도 호출자가 줄 전체를 코드 본문으로 소비하므로 p_end를 채운다. */
    *p_end = off;
    return ret;
}


/* HTML 블록의 시작과 끝을 검사할 때 공통으로 사용하는 태그 이름과 길이 */
typedef struct TAG_tag TAG;
struct TAG_tag {
    const CHAR* name;
    unsigned len    : 8;
};

#ifdef X
    #undef X
#endif
#define X(name)     { _T(name), (sizeof(_T(name))-1) / sizeof(CHAR) }
#define Xend        { NULL, 0 }

static const TAG t1[] = { X("pre"), X("script"), X("style"), X("textarea"), Xend };

static const TAG a6[] = { X("address"), X("article"), X("aside"), Xend };
static const TAG b6[] = { X("base"), X("basefont"), X("blockquote"), X("body"), Xend };
static const TAG c6[] = { X("caption"), X("center"), X("col"), X("colgroup"), Xend };
static const TAG d6[] = { X("dd"), X("details"), X("dialog"), X("dir"),
                          X("div"), X("dl"), X("dt"), Xend };
static const TAG f6[] = { X("fieldset"), X("figcaption"), X("figure"), X("footer"),
                          X("form"), X("frame"), X("frameset"), Xend };
static const TAG h6[] = { X("h1"), X("h2"), X("h3"), X("h4"), X("h5"), X("h6"),
                          X("head"), X("header"), X("hr"), X("html"), Xend };
static const TAG i6[] = { X("iframe"), Xend };
static const TAG l6[] = { X("legend"), X("li"), X("link"), Xend };
static const TAG m6[] = { X("main"), X("menu"), X("menuitem"), Xend };
static const TAG n6[] = { X("nav"), X("noframes"), Xend };
static const TAG o6[] = { X("ol"), X("optgroup"), X("option"), Xend };
static const TAG p6[] = { X("p"), X("param"), Xend };
static const TAG s6[] = { X("search"), X("section"), X("summary"), Xend };
static const TAG t6[] = { X("table"), X("tbody"), X("td"), X("tfoot"), X("th"),
                          X("thead"), X("title"), X("tr"), X("track"), Xend };
static const TAG u6[] = { X("ul"), Xend };
static const TAG xx[] = { Xend };

#undef X
#undef Xend

/* CommonMark의 일곱 가지 HTML 블록 중 해당 유형을 반환한다. 일치하지 않으면 false다. */
static int
md_is_html_block_start_condition(MD_CTX* ctx, OFF beg)
{
    /* 유형 6을 여는 태그가 많아 두 단계로 후보를 좁힌다. */
    static const TAG* map6[26] = {
        a6, b6, c6, d6, xx, f6, xx, h6, i6, xx, xx, l6, m6,
        n6, o6, p6, xx, xx, s6, t6, u6, xx, xx, xx, xx, xx
    };
    OFF off = beg + 1;
    int i;

    /* 유형 1은 script, pre, style 등 별도의 종료 태그를 찾는 블록이다. */
    for(i = 0; t1[i].name != NULL; i++) {
        if(off + t1[i].len <= ctx->size) {
            if(md_ascii_case_eq(STR(off), t1[i].name, t1[i].len)) {
                OFF tmp = off + t1[i].len;
                if(tmp >= ctx->size || ISBLANK(tmp) || ISNEWLINE(tmp) || CH(tmp) == _T('>'))
                    return 1;
                /* 스스로 닫히는 유형 1 태그를 유형 7로도 다시 분류하지 않는다. */
                if(tmp+1 < ctx->size && CH(tmp) == _T('/') && CH(tmp+1) == _T('>'))
                    return false;
            }
        }
    }

    /* 유형 2는 '<!--'로 시작하는 주석이다. */
    if(off + 3 < ctx->size  &&  CH(off) == _T('!')  &&  CH(off+1) == _T('-')  &&  CH(off+2) == _T('-'))
        return 2;

    /* 유형 3은 '<?'로 시작하는 처리 명령이다. */
    if(off < ctx->size  &&  CH(off) == _T('?'))
        return 3;

    /* 유형 4와 5는 '<!'를 공유한다. */
    if(off < ctx->size  &&  CH(off) == _T('!')) {
        /* 유형 4는 '<!' 뒤에 ASCII 영문자가 오는 선언이다. */
        if(off + 1 < ctx->size  &&  ISALPHA(off+1))
            return 4;

        /* 유형 5는 '<![CDATA['로 시작한다. */
        if(off + 8 < ctx->size) {
            if(md_ascii_eq(STR(off), _T("![CDATA["), 8))
                return 5;
        }
    }

    /* 유형 6은 위 목록에 등록된 블록 태그로 시작한다. */
    if(off + 1 < ctx->size  &&  (ISALPHA(off) || (CH(off) == _T('/') && ISALPHA(off+1)))) {
        int slot;
        const TAG* tags;

        if(CH(off) == _T('/'))
            off++;

        slot = (ISUPPER(off) ? CH(off) - 'A' : CH(off) - 'a');
        tags = map6[slot];

        for(i = 0; tags[i].name != NULL; i++) {
            if(off + tags[i].len <= ctx->size) {
                if(md_ascii_case_eq(STR(off), tags[i].name, tags[i].len)) {
                    OFF tmp = off + tags[i].len;
                    if(tmp >= ctx->size)
                        return 6;
                    if(ISBLANK(tmp) || ISNEWLINE(tmp) || CH(tmp) == _T('>'))
                        return 6;
                    if(tmp+1 < ctx->size && CH(tmp) == _T('/') && CH(tmp+1) == _T('>'))
                        return 6;
                    continue;
                }
            }
        }
    }

    /* 유형 7은 그 밖의 완전한 여는 태그 또는 닫는 태그다. */
    if(off + 1 < ctx->size) {
        OFF end;

        if(md_is_html_tag(ctx, NULL, 0, beg, ctx->size, &end)) {
            /* 태그 뒤에는 공백과 줄바꿈만 올 수 있다. */
            while(end < ctx->size  &&  ISWHITESPACE(end))
                end++;
            if(end >= ctx->size  ||  ISNEWLINE(end))
                return 7;
        }
    }

    return false;
}

/* 현재 줄의 beg부터 끝까지 대소문자를 구분해 what을 찾는다. */
static int
md_line_contains(MD_CTX* ctx, OFF beg, const CHAR* what, SZ what_len, OFF* p_end)
{
    OFF i;
    for(i = beg; i + what_len < ctx->size; i++) {
        if(ISNEWLINE(i))
            break;
        if(memcmp(STR(i), what, what_len * sizeof(CHAR)) == 0) {
            *p_end = i + what_len;
            return true;
        }
    }

    *p_end = i;
    return false;
}

/* HTML 유형에 맞는 종료 조건을 검사한다. 끝나는 줄이 아니어도 줄 전체가 HTML에 속하므로
 * p_end는 항상 기록한다. */
static int
md_is_html_block_end_condition(MD_CTX* ctx, OFF beg, OFF* p_end)
{
    switch(ctx->html_block_type) {
        case 1:
        {
            OFF off = beg;
            int i;

            while(off+1 < ctx->size  &&  !ISNEWLINE(off)) {
                if(CH(off) == _T('<')  &&  CH(off+1) == _T('/')) {
                    for(i = 0; t1[i].name != NULL; i++) {
                        if(off + 2 + t1[i].len < ctx->size) {
                            if(md_ascii_case_eq(STR(off+2), t1[i].name, t1[i].len)  &&
                               CH(off+2+t1[i].len) == _T('>'))
                            {
                                *p_end = off+2+t1[i].len+1;
                                return true;
                            }
                        }
                    }
                }
                off++;
            }
            *p_end = off;
            return false;
        }

        case 2:
            return (md_line_contains(ctx, beg, _T("-->"), 3, p_end) ? 2 : false);

        case 3:
            return (md_line_contains(ctx, beg, _T("?>"), 2, p_end) ? 3 : false);

        case 4:
            return (md_line_contains(ctx, beg, _T(">"), 1, p_end) ? 4 : false);

        case 5:
            return (md_line_contains(ctx, beg, _T("]]>"), 3, p_end) ? 5 : false);

        case 6:     MD_FALLTHROUGH();
        case 7:
            if(beg >= ctx->size  ||  ISNEWLINE(beg)) {
                /* 유형 6과 7은 빈 줄에서 끝난다. */
                *p_end = beg;
                return ctx->html_block_type;
            }
            return false;

        default:
            MD_UNREACHABLE();
    }
    return false;
}


/* 새 목록 기호가 앞선 항목과 같은 목록으로 이어질 수 있는지 비교한다. */
static int
md_is_container_compatible(const MD_CONTAINER* pivot, const MD_CONTAINER* container)
{
    /* 인용문은 목록처럼 항목이 나뉘지 않는다. */
    if(container->ch == _T('>'))
        return false;

    if(container->ch != pivot->ch)
        return false;
    if(container->mark_indent > pivot->contents_indent)
        return false;

    return true;
}

/* 새로 시작한 인용문이나 목록의 상태를 컨테이너 스택에 쌓는다. */
static int
md_push_container(MD_CTX* ctx, const MD_CONTAINER* container)
{
    if(ctx->n_containers >= ctx->alloc_containers) {
        MD_CONTAINER* new_containers;

        ctx->alloc_containers = (ctx->alloc_containers > 0
                ? ctx->alloc_containers + ctx->alloc_containers / 2
                : 16);
        new_containers = realloc(ctx->containers, ctx->alloc_containers * sizeof(MD_CONTAINER));
        if(new_containers == NULL) {
            MD_LOG("realloc() failed.");
            return -1;
        }

        ctx->containers = new_containers;
    }

    memcpy(&ctx->containers[ctx->n_containers++], container, sizeof(MD_CONTAINER));
    return 0;
}

/* 새로 열린 컨테이너들을 바깥쪽부터 차례로 블록 배열에 기록한다. */
static int
md_enter_child_containers(MD_CTX* ctx, int n_children)
{
    int i;
    int ret = 0;

    for(i = ctx->n_containers - n_children; i < ctx->n_containers; i++) {
        MD_CONTAINER* c = &ctx->containers[i];
        int is_ordered_list = false;

        switch(c->ch) {
            case _T(')'):
            case _T('.'):
                is_ordered_list = true;
                MD_FALLTHROUGH();

            case _T('-'):
            case _T('+'):
            case _T('*'):
                /* 나중에 빈 줄 때문에 느슨한 목록으로 판명되면 시작 블록을 고칠 수
                 * 있도록 바이트 위치를 저장한다. */
                MD_CHECK(md_end_current_block(ctx));
                c->block_byte_off = ctx->n_block_bytes;

                MD_CHECK(md_push_container_bytes(ctx,
                                (is_ordered_list ? MD_BLOCK_OL : MD_BLOCK_UL),
                                c->start, c->ch, MD_BLOCK_CONTAINER_OPENER));
                MD_CHECK(md_push_container_bytes(ctx, MD_BLOCK_LI,
                                c->task_mark_off,
                                (c->is_task ? CH(c->task_mark_off) : 0),
                                MD_BLOCK_CONTAINER_OPENER));
                c->li_block_byte_end = ctx->n_block_bytes;
                break;

            case _T('>'):
                MD_CHECK(md_push_container_bytes(ctx,
                                (c->is_admonition ? MD_BLOCK_ADMONITION : MD_BLOCK_QUOTE),
                                0, c->admonition_type, MD_BLOCK_CONTAINER_OPENER));
                break;

            default:
                MD_UNREACHABLE();
                break;
        }
    }

abort:
    return ret;
}

/* 더 이어지지 않는 컨테이너를 가장 안쪽부터 닫아 지정한 깊이까지 돌아간다. */
static int
md_leave_child_containers(MD_CTX* ctx, int n_keep)
{
    int ret = 0;

    while(ctx->n_containers > n_keep) {
        MD_CONTAINER* c = &ctx->containers[ctx->n_containers-1];
        int is_ordered_list = false;

        switch(c->ch) {
            case _T(')'):
            case _T('.'):
                is_ordered_list = true;
                MD_FALLTHROUGH();

            case _T('-'):
            case _T('+'):
            case _T('*'):
                MD_CHECK(md_push_container_bytes(ctx, MD_BLOCK_LI,
                                c->task_mark_off, (c->is_task ? CH(c->task_mark_off) : 0),
                                MD_BLOCK_CONTAINER_CLOSER));
                MD_CHECK(md_push_container_bytes(ctx,
                                (is_ordered_list ? MD_BLOCK_OL : MD_BLOCK_UL), 0,
                                c->ch, MD_BLOCK_CONTAINER_CLOSER));
                break;

            case _T('>'):
                MD_CHECK(md_push_container_bytes(ctx,
                                (c->is_admonition ? MD_BLOCK_ADMONITION : MD_BLOCK_QUOTE),
                                0, c->admonition_type, MD_BLOCK_CONTAINER_CLOSER));
                break;

            default:
                MD_UNREACHABLE();
                break;
        }

        ctx->n_containers--;
    }

abort:
    return ret;
}

/* 줄 앞의 기호로 인용문, 순서 없는 목록, 순서 있는 목록을 구분한다. */
static int
md_is_container_mark(MD_CTX* ctx, unsigned indent, OFF beg, OFF* p_end, MD_CONTAINER* p_container)
{
    OFF off = beg;
    OFF max_end;

    if(off >= ctx->size  ||  indent >= ctx->code_indent_offset)
        return false;

    /* 인용문을 여는 '>'인지 확인한다. */
    if(CH(off) == _T('>')) {
        off++;
        p_container->ch = _T('>');
        p_container->is_loose = false;
        p_container->is_task = false;
        p_container->mark_indent = indent;
        p_container->contents_indent = indent + 1;
        *p_end = off;
        return true;
    }

    /* 글머리 기호가 있는 목록 항목인지 확인한다. */
    if(ISANYOF(off, _T("-+*"))  &&  (off+1 >= ctx->size || ISBLANK(off+1) || ISNEWLINE(off+1))) {
        p_container->ch = CH(off);
        p_container->is_loose = false;
        p_container->is_task = false;
        p_container->mark_indent = indent;
        p_container->contents_indent = indent + 1;
        *p_end = off+1;
        return true;
    }

    /* 숫자 뒤에 구분자가 붙는 목록인지 확인한다. */
    max_end = off + 9;
    if(max_end > ctx->size)
        max_end = ctx->size;
    p_container->start = 0;
    while(off < max_end  &&  ISDIGIT(off)) {
        p_container->start = p_container->start * 10 + CH(off) - _T('0');
        off++;
    }
    if(off > beg  &&
       off < ctx->size  &&
       (CH(off) == _T('.') || CH(off) == _T(')'))  &&
       (off+1 >= ctx->size || ISBLANK(off+1) || ISNEWLINE(off+1)))
    {
        p_container->ch = CH(off);
        p_container->is_loose = false;
        p_container->is_task = false;
        p_container->mark_indent = indent;
        p_container->contents_indent = indent + off - beg + 1;
        *p_end = off+1;
        return true;
    }

    return false;
}

/* 탭은 다음 탭 위치까지 이동하므로 실제 소비한 문자 수와 들여쓰기 칸 수를 따로 계산한다. */
static unsigned
md_line_indentation(MD_CTX* ctx, unsigned total_indent, OFF beg, OFF* p_end)
{
    OFF off = beg;
    unsigned indent = total_indent;

    while(off < ctx->size  &&  ISBLANK(off)) {
        if(CH(off) == _T('\t'))
            indent = (indent + 4) & ~3;
        else
            indent++;
        off++;
    }

    *p_end = off;
    return indent - total_indent;
}

static const MD_LINE_ANALYSIS md_dummy_blank_line = { MD_LINE_BLANK, 0, 0, 0, 0, 0 };

/* 현재 줄의 들여쓰기와 열린 컨테이너, 직전 블록을 함께 보고 줄의 유형과 본문 범위를
 * 결정한다. md_process_line()은 이 결과로 블록을 계속할지 새로 열지 정한다. */
static int
md_analyze_line(MD_CTX* ctx, OFF beg, OFF* p_end,
                const MD_LINE_ANALYSIS* pivot_line, MD_LINE_ANALYSIS* line)
{
    unsigned total_indent = 0;
    int n_parents = 0;
    int n_brothers = 0;
    int n_children = 0;
    MD_CONTAINER container = { 0 };
    int prev_line_has_list_loosening_effect = ctx->last_line_has_list_loosening_effect;
    OFF off = beg;
    OFF hr_killer = 0;
    int n_implicit_parents_beg = 0;
    int n_implicit_parents_end = 0;
    int ret = 0;

    line->indent = md_line_indentation(ctx, total_indent, off, &off);
    total_indent += line->indent;
    line->beg = off;
    line->enforce_new_block = false;

    /* 들여쓰기와 '>'를 따라가며 기존 컨테이너 중 어디까지가 이 줄의 부모인지 구한다. */
    while(n_parents < ctx->n_containers) {
        MD_CONTAINER* c = &ctx->containers[n_parents];

        if(c->ch == _T('>')  &&  line->indent < ctx->code_indent_offset  &&
            off < ctx->size  &&  CH(off) == _T('>'))
        {
            /* 인용문 표시를 확인한다. */
            off++;
            total_indent++;
            line->indent = md_line_indentation(ctx, total_indent, off, &off);
            total_indent += line->indent;

            /* '>' 바로 뒤의 공백 한 칸까지 인용문 표시에 포함한다. */
            if(line->indent > 0)
                line->indent--;

            line->beg = off;

        } else if(c->ch != _T('>')  &&  line->indent >= c->contents_indent) {
            /* 목록 본문의 들여쓰기와 비교한다. */
            line->indent -= c->contents_indent;
        } else {
            break;
        }

        n_parents++;
    }

    if(off >= ctx->size  ||  ISNEWLINE(off)) {
        /* 빈 줄은 들여쓰기가 없어도 목록 안에 남을 수 있다. */
        if(n_brothers + n_children == 0) {
            n_implicit_parents_beg = n_parents;

            while(n_parents < ctx->n_containers  &&  ctx->containers[n_parents].ch != _T('>')) {
                if(ctx->last_n_implicit_parents_beg <= n_parents  &&
                   n_parents <= ctx->last_n_implicit_parents_end  &&
                   ctx->last_n_implicit_parents_end - ctx->last_n_implicit_parents_beg > 0)
                {
                    /* [beg, end) 사이의 부모는 모두 목록이다. 이 구간에서 시작한 빈 줄은
                     * 같은 깊이까지 이어지므로 계산 결과를 재사용한다. */
                    n_parents = ctx->last_n_implicit_parents_end;
                    break;
                }

                n_parents++;
            }

            n_implicit_parents_end = n_parents;
        }
    }

    while(true) {
        /* 열린 울타리 코드 블록이 계속되는지 먼저 확인한다. */
        if(pivot_line->type == MD_LINE_FENCEDCODE) {
            line->beg = off;

            /* 닫는 울타리는 내부적으로 빈 줄로 바꿔 블록을 끝낸다. 다른 줄은 모두 코드
             * 본문이다. */
            if(line->indent < ctx->code_indent_offset) {
                if(md_is_closing_code_fence(ctx, CH(pivot_line->beg), off, &off)) {
                    line->type = MD_LINE_BLANK;
                    ctx->last_line_has_list_loosening_effect = false;
                    break;
                }
            }

            /* 여는 울타리만큼의 들여쓰기를 본문에서 뺀다. */
            if(n_parents == ctx->n_containers) {
                if(line->indent > pivot_line->indent)
                    line->indent -= pivot_line->indent;
                else
                    line->indent = 0;

                line->type = MD_LINE_FENCEDCODE;
                break;
            }
        }

        /* 앞에서 시작한 HTML 블록이 이어지는지 검사한다. */
        if(pivot_line->type == MD_LINE_HTML  &&  ctx->html_block_type > 0) {
            if(n_parents < ctx->n_containers) {
                /* 바깥 컨테이너가 끝나면 그 안의 HTML 블록도 함께 끝난다. */
                ctx->html_block_type = 0;
            } else {
                int html_block_type;

                html_block_type = md_is_html_block_end_condition(ctx, off, &off);
                if(html_block_type > 0) {
                    MD_ASSERT(html_block_type == ctx->html_block_type);

                    /* 이 줄을 마지막으로 블록을 닫는다. */
                    ctx->html_block_type = 0;

                    /* 종료 조건에 따라 현재 줄 자체가 빈 줄일 수도 있다. */
                    if(html_block_type == 6 || html_block_type == 7) {
                        line->type = MD_LINE_BLANK;
                        line->indent = 0;
                        break;
                    }
                }

                line->type = MD_LINE_HTML;
                n_parents = ctx->n_containers;
                break;
            }
        }

        /* 공백을 지나 줄 끝에 도달했는지 확인한다. */
        if(off >= ctx->size  ||  ISNEWLINE(off)) {
            if(pivot_line->type == MD_LINE_INDENTEDCODE  &&  n_parents == ctx->n_containers) {
                line->type = MD_LINE_INDENTEDCODE;
                if(line->indent > ctx->code_indent_offset)
                    line->indent -= ctx->code_indent_offset;
                else
                    line->indent = 0;
                ctx->last_line_has_list_loosening_effect = false;
            } else {
                line->type = MD_LINE_BLANK;
                ctx->consecutive_blank_lines++;
                ctx->last_line_has_list_loosening_effect = (n_parents > 0  &&
                        n_brothers + n_children == 0  &&
                        ctx->containers[n_parents-1].ch != _T('>'));
            }
            break;
        } else {
            /* CommonMark에서는 목록 항목이 빈 줄 두 개 이상으로 시작할 수 없다. 이 경우
             * 목록을 끝내야 한다. */
            if(ctx->consecutive_blank_lines >= 2) {
                if(n_parents > 0  &&  n_parents == ctx->n_containers  &&
                   ctx->containers[n_parents-1].ch != _T('>')  &&
                   n_brothers + n_children == 0  &&  ctx->current_block == NULL  &&
                   ctx->n_block_bytes == ctx->containers[n_parents-1].li_block_byte_end  &&
                   !ctx->containers[n_parents-1].li_has_content)
                {
                    line->indent += ctx->containers[n_parents-1].contents_indent;
                    n_parents--;
                }
            }
            ctx->consecutive_blank_lines = 0;

            ctx->last_line_has_list_loosening_effect = false;
        }

        /* 앞 문단을 제목으로 바꿀 밑줄인지 먼저 검사한다. */
        if(line->indent < ctx->code_indent_offset  &&  pivot_line->type == MD_LINE_TEXT
            &&  off < ctx->size  &&  ISANYOF2(off, _T('='), _T('-'))
            &&  (n_parents == ctx->n_containers))
        {
            unsigned level;

            if(md_is_setext_underline(ctx, off, &off, &level)) {
                line->type = MD_LINE_SETEXTUNDERLINE;
                line->data = level;
                break;
            }
        }

        /* 제목의 밑줄이 아니라면 가로 구분선인지 확인한다. */
        if(line->indent < ctx->code_indent_offset
            &&  off < ctx->size  &&  off >= hr_killer)
        {
            if(md_is_hr_line(ctx, off, &off, &hr_killer)) {
                line->type = MD_LINE_HR;
                break;
            }
        }

        /* 같은 목록에 속하는 다음 항목이 시작되는지 살핀다. */
        if(n_parents < ctx->n_containers  &&  n_brothers + n_children == 0) {
            OFF tmp;

            if(md_is_container_mark(ctx, line->indent, off, &tmp, &container)  &&
               md_is_container_compatible(&ctx->containers[n_parents], &container))
            {
                pivot_line = &md_dummy_blank_line;

                off = tmp;

                total_indent += container.contents_indent - container.mark_indent;
                line->indent = md_line_indentation(ctx, total_indent, off, &off);
                total_indent += line->indent;
                line->beg = off;

                /* 기호 뒤의 공백 일부는 목록 기호에 포함된다. */
                if(off >= ctx->size || ISNEWLINE(off)) {
                    container.contents_indent++;
                } else if(line->indent <= ctx->code_indent_offset) {
                    container.contents_indent += line->indent;
                    line->indent = 0;
                } else {
                    container.contents_indent += 1;
                    line->indent--;
                }

                ctx->containers[n_parents].mark_indent = container.mark_indent;
                ctx->containers[n_parents].contents_indent = container.contents_indent;

                n_brothers++;
                continue;
            }
        }

        /* 들여쓰기 코드는 진행 중인 문단을 중간에서 끊을 수 없다. */
        if(line->indent >= ctx->code_indent_offset  &&  (pivot_line->type != MD_LINE_TEXT)) {
            line->type = MD_LINE_INDENTEDCODE;
            line->indent -= ctx->code_indent_offset;
            line->data = 0;
            break;
        }

        /* 인용문이나 목록이 새로 시작되는지 확인한다. */
        if(line->indent < ctx->code_indent_offset  &&
           md_is_container_mark(ctx, line->indent, off, &off, &container))
        {
            if(pivot_line->type == MD_LINE_TEXT  &&  n_parents == ctx->n_containers  &&
                        (off >= ctx->size || ISNEWLINE(off))  &&  container.ch != _T('>'))
            {
                /* 본문이 비어 있는 목록 기호만으로 문단을 끊을 수 없다. */
            } else if(pivot_line->type == MD_LINE_TEXT  &&  n_parents == ctx->n_containers  &&
                        ISANYOF2_(container.ch, _T('.'), _T(')'))  &&  container.start != 1)
            {
                /* 문단을 끊고 순서 있는 목록을 시작하려면 첫 번호가 1이어야 한다. */
            } else {
                total_indent += container.contents_indent - container.mark_indent;
                line->indent = md_line_indentation(ctx, total_indent, off, &off);
                total_indent += line->indent;

                line->beg = off;
                line->data = (unsigned char)container.ch;

                /* 기호 뒤의 공백 중 어디까지를 목록 표시에 포함할지 계산한다. */
                if(off >= ctx->size || ISNEWLINE(off)) {
                    container.contents_indent++;
                } else if(line->indent <= ctx->code_indent_offset) {
                    container.contents_indent += line->indent;
                    line->indent = 0;
                } else {
                    container.contents_indent += 1;
                    line->indent--;
                }

                if(n_brothers + n_children == 0)
                    pivot_line = &md_dummy_blank_line;

                if(n_children == 0)
                    MD_CHECK(md_leave_child_containers(ctx, n_parents + n_brothers));

                n_children++;
                MD_CHECK(md_push_container(ctx, &container));
                continue;
            }
        }

        /* 이전 표가 계속되는지 확인한다. */
        if(pivot_line->type == MD_LINE_TABLE  &&  n_parents == ctx->n_containers) {
            line->type = MD_LINE_TABLE;
            break;
        }

        /* '#'로 시작하는 제목을 검사한다. */
        if(line->indent < ctx->code_indent_offset  &&
                off < ctx->size  &&  CH(off) == _T('#'))
        {
            unsigned level;

            if(md_is_atxheader_line(ctx, off, &line->beg, &off, &level)) {
                line->type = MD_LINE_ATXHEADER;
                line->data = level;
                break;
            }
        }

        /* 코드 블록을 여는 울타리인지 확인한다. */
        if(line->indent < ctx->code_indent_offset  &&
                off < ctx->size  &&  ISANYOF2(off, _T('`'), _T('~')))
        {
            if(md_is_opening_code_fence(ctx, off, &off)) {
                line->type = MD_LINE_FENCEDCODE;
                line->data = 1;
                line->enforce_new_block = true;
                break;
            }
        }

        /* HTML 블록의 시작인지 판별한다. */
        if(off < ctx->size  &&  CH(off) == _T('<')
            &&  !(ctx->parser.flags & MD_FLAG_NOHTMLBLOCKS))
        {
            ctx->html_block_type = md_is_html_block_start_condition(ctx, off);

            /* 유형 7은 진행 중인 문단을 끊을 수 없다. */
            if(ctx->html_block_type == 7  &&  pivot_line->type == MD_LINE_TEXT)
                ctx->html_block_type = 0;

            if(ctx->html_block_type > 0) {
                /* 한 줄에서 HTML 블록이 시작하고 끝날 수도 있다. */
                if(md_is_html_block_end_condition(ctx, off, &off) == ctx->html_block_type) {
                    /* 현재 줄에서 블록이 끝났다고 표시한다. */
                    ctx->html_block_type = 0;
                }

                line->enforce_new_block = true;
                line->type = MD_LINE_HTML;
                break;
            }
        }

        /* 앞 줄을 표 머리글로 만드는 구분 행인지 살핀다. */
        if((ctx->parser.flags & MD_FLAG_TABLES)  &&  pivot_line->type == MD_LINE_TEXT
            &&  off < ctx->size  &&  ISANYOF3(off, _T('|'), _T('-'), _T(':'))
            &&  n_parents == ctx->n_containers)
        {
            unsigned col_count;

            if(ctx->current_block != NULL  &&  ctx->current_block->n_lines == 1  &&
                md_is_table_underline(ctx, off, &off, &col_count))
            {
                line->data = col_count;
                line->type = MD_LINE_TABLEUNDERLINE;
                break;
            }
        }

        /* 특별한 구문과 맞지 않으면 일반 텍스트다. */
        line->type = MD_LINE_TEXT;
        if(pivot_line->type == MD_LINE_TEXT  &&  n_brothers + n_children == 0) {
            /* 인용 기호나 들여쓰기가 생략돼도 문단의 연속 줄이면 부모를 유지한다. */
            n_parents = ctx->n_containers;
        }

        /* 할 일 목록의 체크 표시가 있는지 확인한다. */
        if((ctx->parser.flags & MD_FLAG_TASKLISTS)  &&  n_brothers + n_children > 0  &&
           ISANYOF_(ctx->containers[ctx->n_containers-1].ch, _T("-+*.)")))
        {
            OFF tmp = off;

            while(tmp < ctx->size  &&  tmp < off + 3  &&  ISBLANK(tmp))
                tmp++;
            if(tmp + 2 < ctx->size  &&  CH(tmp) == _T('[')  &&
               ISANYOF(tmp+1, _T("xX "))  &&  CH(tmp+2) == _T(']')  &&
               (tmp + 3 == ctx->size  ||  ISBLANK(tmp+3)  ||  ISNEWLINE(tmp+3)))
            {
                MD_CONTAINER* task_container = (n_children > 0 ? &ctx->containers[ctx->n_containers-1] : &container);
                task_container->is_task = true;
                task_container->task_mark_off = tmp + 1;
                off = tmp + 3;
                while(off < ctx->size  &&  ISWHITESPACE(off))
                    off++;
                line->beg = off;
            }
        }

        break;
    }

    /* 컨테이너와 코드 블록이 소비한 부분만 빼고 원문의 들여쓰기를 보존한다. 탭의 일부만
     * 쓴 경우 남은 칸 수를 따로 기록한다. */
    if(line->indent > 0  &&
       (line->type == MD_LINE_INDENTEDCODE  ||  line->type == MD_LINE_HTML  ||
        (line->type == MD_LINE_FENCEDCODE  &&  !line->enforce_new_block)))
    {
        unsigned consumed_indent = total_indent - line->indent;
        unsigned indent = 0;
        OFF tmp = beg;

        while(tmp < line->beg  &&  indent < consumed_indent) {
            if(CH(tmp) == _T('\t'))
                indent = (indent + 4) & ~3;
            else
                indent++;
            tmp++;
        }
        line->beg = tmp;
        line->indent = indent - consumed_indent;
    }

    /* 모든 줄에서 실행되는 탐색이므로 가능한 경우 최적화된 memchr()로 줄 끝을 찾는다. */
    while(off < ctx->size && !ISNEWLINE(off)) {
        /* 같은 범위를 두 번 읽으므로 CPU 캐시에 남도록 한 번에 살피는 범위를 제한한다. */
        static const SZ max_lookahead = 2048;

        if(ctx->cr_horizon <= off  &&  ctx->cr_horizon < ctx->size) {
            OFF scan_from = MAX(off, ctx->cr_horizon);
            SZ scan_len = MIN(max_lookahead, ctx->size - scan_from);
            const CHAR* ptr = (const CHAR*) md_memchr(ctx->text + scan_from, _T('\r'), scan_len);
            ctx->cr_horizon = (ptr != NULL ? ptr - ctx->text : scan_from + scan_len);
        }
        if(ctx->lf_horizon <= off  &&  ctx->lf_horizon < ctx->size) {
            OFF scan_from = MAX(off, ctx->lf_horizon);
            SZ scan_len = MIN(max_lookahead, ctx->size - scan_from);
            const CHAR* ptr = (const CHAR*) md_memchr(ctx->text + scan_from, _T('\n'), scan_len);
            ctx->lf_horizon = (ptr != NULL ? ptr - ctx->text : scan_from + scan_len);
        }
        off = MIN(ctx->cr_horizon, ctx->lf_horizon);
    }

    /* 줄바꿈 직전 위치를 본문의 끝으로 기록한다. */
    line->end = off;

    /* ATX 제목 끝에 선택적으로 붙은 '#' 묶음은 본문에서 제외한다. */
    if(line->type == MD_LINE_ATXHEADER) {
        OFF tmp = line->end;
        while(tmp > line->beg && ISBLANK(tmp-1))
            tmp--;
        while(tmp > line->beg && CH(tmp-1) == _T('#'))
            tmp--;
        if(tmp == line->beg || ISBLANK(tmp-1) || (ctx->parser.flags & MD_FLAG_PERMISSIVEATXHEADERS))
            line->end = tmp;
    }

    /* 끝에 붙은 공백을 잘라 낸다. */
    if(line->type != MD_LINE_INDENTEDCODE  &&  line->type != MD_LINE_FENCEDCODE  && line->type != MD_LINE_HTML) {
        while(line->end > line->beg && ISBLANK(line->end-1))
            line->end--;
    }

    /* 다음 줄에서 시작하도록 줄바꿈도 소비한다. */
    if(off < ctx->size && CH(off) == _T('\r'))
        off++;
    if(off < ctx->size && CH(off) == _T('\n'))
        off++;

    *p_end = off;

    /* 빈 줄을 지난 뒤 같은 목록이 계속되면 느슨한 목록으로 표시한다. */
    if(prev_line_has_list_loosening_effect  &&  line->type != MD_LINE_BLANK  &&  n_parents + n_brothers > 0) {
        MD_CONTAINER* c = &ctx->containers[n_parents + n_brothers - 1];
        if(c->ch != _T('>')) {
            MD_BLOCK* block = (MD_BLOCK*) (((char*)ctx->block_bytes) + c->block_byte_off);
            block->flags |= MD_BLOCK_LOOSE_LIST;
        }
    }

    /* 이 줄을 감싸지 않는 컨테이너를 닫는다. */
    if(n_children == 0  &&  n_parents + n_brothers < ctx->n_containers)
        MD_CHECK(md_leave_child_containers(ctx, n_parents + n_brothers));

    /* 이 줄의 기호가 연 컨테이너를 반영한다. */
    if(n_brothers > 0) {
        MD_ASSERT(n_brothers == 1);
        MD_CHECK(md_push_container_bytes(ctx, MD_BLOCK_LI,
                    ctx->containers[n_parents].task_mark_off,
                    (ctx->containers[n_parents].is_task ? CH(ctx->containers[n_parents].task_mark_off) : 0),
                    MD_BLOCK_CONTAINER_CLOSER));
        MD_CHECK(md_push_container_bytes(ctx, MD_BLOCK_LI,
                    container.task_mark_off,
                    (container.is_task ? CH(container.task_mark_off) : 0),
                    MD_BLOCK_CONTAINER_OPENER));
        ctx->containers[n_parents].li_block_byte_end = ctx->n_block_bytes;
        ctx->containers[n_parents].li_has_content = false;
        ctx->containers[n_parents].is_task = container.is_task;
        ctx->containers[n_parents].task_mark_off = container.task_mark_off;
    }

    if(n_children > 0) {
        /* 인용문 첫머리에 알림 유형을 지정하는 태그가 있는지 검사한다. */
        if((ctx->parser.flags & MD_FLAG_ADMONITIONS)  &&  n_children > 0  &&
           ctx->containers[ctx->n_containers-1].ch == _T('>')  &&  line->type == MD_LINE_TEXT  &&
           3 < line->end - line->beg  && line->end - line->beg < 16  &&
           CH(line->beg) == _T('[') && CH(line->beg+1) == _T('!') && CH(line->end-1) == _T(']'))
        {
            unsigned i;

            for(i = 0; i < SIZEOF_ARRAY(MD_ADMONITION_TAGS); i++) {
                if(line->end - line->beg == md_strlen(MD_ADMONITION_TAGS[i]) + 3  &&
                   md_ascii_case_eq(STR(line->beg+2), MD_ADMONITION_TAGS[i], line->end - line->beg - 3))
                {
                    ctx->containers[ctx->n_containers-1].is_admonition = true;
                    ctx->containers[ctx->n_containers-1].admonition_type = i;
                    line->type = MD_LINE_BLANK;
                    break;
                }
            }
        }

        /* 이번에 연 모든 자식 컨테이너의 시작을 기록한다. */
        MD_CHECK(md_enter_child_containers(ctx, n_children));
    }

    /* 참조 정의를 떼어 내 블록이 사라져도 목록 항목 자체는 비어 있지 않을 수 있다. */
    if(line->type != MD_LINE_BLANK  &&  line->beg < line->end  &&
       ctx->n_containers > 0  &&  ctx->containers[ctx->n_containers-1].ch != _T('>'))
        ctx->containers[ctx->n_containers-1].li_has_content = true;

    ctx->last_n_implicit_parents_beg = n_implicit_parents_beg;
    ctx->last_n_implicit_parents_end = n_implicit_parents_end;

abort:
    return ret;
}

/* 분석된 줄을 블록에 반영한다. 앞줄의 의미를 바꾸는 밑줄은 일반적인 블록 전환보다 먼저
 * 처리한다. */
static int
md_process_line(MD_CTX* ctx, const MD_LINE_ANALYSIS** p_pivot_line, MD_LINE_ANALYSIS* line)
{
    const MD_LINE_ANALYSIS* pivot_line = *p_pivot_line;
    int ret = 0;

    /* 빈 줄은 현재 말단 블록을 끝낸다. */
    if(line->type == MD_LINE_BLANK) {
        MD_CHECK(md_end_current_block(ctx));
        /* 닫는 울타리도 내부적으로는 빈 줄로 바뀐다. 빈 줄 보존 옵션에는 실제로 내용이
         * 없는 줄만 센다. */
        if((ctx->parser.flags & MD_FLAG_PRESERVEBLANKLINES)  &&  line->beg >= line->end)
            ctx->n_blank_lines++;
        *p_pivot_line = &md_dummy_blank_line;
        return 0;
    }

    /* 블록 사이의 빈 줄은 다음 블록보다 먼저 알린다. */
    MD_CHECK(md_flush_blank_lines(ctx));

    if(line->enforce_new_block)
        MD_CHECK(md_end_current_block(ctx));

    /* 제목이나 구분선처럼 한 줄만으로 완성되는 블록이다. */
    if(line->type == MD_LINE_HR || line->type == MD_LINE_ATXHEADER) {
        MD_CHECK(md_end_current_block(ctx));

        /* 현재 줄 하나로 블록을 열고 닫는다. */
        MD_CHECK(md_start_new_block(ctx, line));
        MD_CHECK(md_add_line_into_current_block(ctx, line));
        MD_CHECK(md_end_current_block(ctx));
        *p_pivot_line = &md_dummy_blank_line;
        return 0;
    }

    /* Setext 밑줄이 앞 문단을 제목으로 바꾸고 그 블록을 끝낸다. */
    if(line->type == MD_LINE_SETEXTUNDERLINE) {
        MD_ASSERT(ctx->current_block != NULL);
        ctx->current_block->type = MD_BLOCK_H;
        ctx->current_block->data = line->data;
        ctx->current_block->flags |= MD_BLOCK_SETEXT_HEADER;
        MD_CHECK(md_add_line_into_current_block(ctx, line));
        MD_CHECK(md_end_current_block(ctx));
        if(ctx->current_block == NULL) {
            *p_pivot_line = &md_dummy_blank_line;
        } else {
            /* 본문이 모두 참조 정의였다면 남은 밑줄이 새 문단의 첫 줄이 된다. */
            line->type = MD_LINE_TEXT;
            *p_pivot_line = line;
        }
        return 0;
    }

    /* 표 구분 행이 앞의 텍스트를 표 머리글로 바꾼다. */
    if(line->type == MD_LINE_TABLEUNDERLINE) {
        MD_ASSERT(ctx->current_block != NULL);
        MD_ASSERT(ctx->current_block->n_lines == 1);
        ctx->current_block->type = MD_BLOCK_TABLE;
        ctx->current_block->data = line->data;
        MD_ASSERT(pivot_line != &md_dummy_blank_line);
        ((MD_LINE_ANALYSIS*)pivot_line)->type = MD_LINE_TABLE;
        MD_CHECK(md_add_line_into_current_block(ctx, line));
        return 0;
    }

    /* 앞과 다른 유형의 줄도 기존 블록을 끝낸다. */
    if(line->type != pivot_line->type)
        MD_CHECK(md_end_current_block(ctx));

    /* 필요하면 이 줄에서 새 블록을 연다. */
    if(ctx->current_block == NULL) {
        MD_CHECK(md_start_new_block(ctx, line));
        *p_pivot_line = line;
    }

    /* 그 밖에는 현재 블록의 다음 줄을 덧붙인다. */
    MD_CHECK(md_add_line_into_current_block(ctx, line));

abort:
    return ret;
}

/* 한 각주의 번호와 인용 횟수, 레이블을 준비한 뒤 본문을 일반 인라인 문법으로 처리한다. */
static int
md_process_footnote_def(MD_CTX* ctx, MD_FOOTNOTE_DEF* def)
{
    MD_BLOCK_FOOTNOTE_DEF_DETAIL det;
    MD_ATTRIBUTE_BUILD label_build = { 0 };
    int ret = 0;

    memset(&det, 0, sizeof(MD_BLOCK_FOOTNOTE_DEF_DETAIL));
    det.id = def->index;
    det.ref_count = def->ref_count;
    MD_CHECK(md_build_attribute(ctx, def->entry.label, def->entry.label_size, 0,
                                &det.label, &label_build));

    MD_ENTER_BLOCK(MD_BLOCK_FOOTNOTE_DEF, &det);
    MD_CHECK(md_process_normal_block_contents(ctx, def->content_lines,
                                              def->n_content_lines));
    MD_LEAVE_BLOCK(MD_BLOCK_FOOTNOTE_DEF, &det);

abort:
    md_free_attribute(ctx, &label_build);
    return ret;
}

/* 문서 본문을 처리한 뒤 실제로 인용된 각주만 첫 인용 순서로 전달한다. */
static int
md_process_footnote_defs(MD_CTX* ctx)
{
    unsigned i;
    int ret = 0;

    if(ctx->footnote_hashtable.n_defs == 0  ||  ctx->next_footnote_index == 0)
        return 0;

    /* 해시 테이블이 정의를 직접 가리키므로 정의는 옮기지 않고 포인터만 순서대로 모은다.
     * 각주를 출력하다 다른 각주가 처음 인용될 수도 있다. */
    ctx->footnote_order = malloc(ctx->footnote_hashtable.n_defs * sizeof(*ctx->footnote_order));
    if(ctx->footnote_order == NULL) {
        MD_LOG("malloc() failed.");
        return -1;
    }
    for(i = 0; i < ctx->footnote_hashtable.n_defs; i++) {
        MD_FOOTNOTE_DEF* def = &ctx->footnote_hashtable.footnote_defs[i];
        if(def->index != 0)
            ctx->footnote_order[def->index - 1] = def;
    }

    MD_ENTER_BLOCK(MD_BLOCK_FOOTNOTE_DEF_SECTION, NULL);

    for(i = 0; i < ctx->next_footnote_index; i++)
        MD_CHECK(md_process_footnote_def(ctx, ctx->footnote_order[i]));

    MD_LEAVE_BLOCK(MD_BLOCK_FOOTNOTE_DEF_SECTION, NULL);

abort:
    free(ctx->footnote_order);
    ctx->footnote_order = NULL;
    return ret;
}

/* 문서 처리의 중심이다. 먼저 줄을 블록으로 묶어 정의를 모두 수집한다. 그다음 각 블록의
 * 인라인을 처리해야 문서 뒤에 정의된 링크도 앞에서 참조할 수 있다. */
static int
md_process_doc(MD_CTX *ctx)
{
    const MD_LINE_ANALYSIS* pivot_line = &md_dummy_blank_line;
    MD_LINE_ANALYSIS line_buf[2];
    MD_LINE_ANALYSIS* line = &line_buf[0];
    OFF off = 0;
    int ret = 0;

    MD_ENTER_BLOCK(MD_BLOCK_DOC, NULL);

    /* 다음 줄과 비교할 기준 줄을 덮어쓰지 않도록 두 버퍼를 번갈아 사용한다. */
    while(off < ctx->size) {
        if(line == pivot_line)
            line = (line == &line_buf[0] ? &line_buf[1] : &line_buf[0]);

        MD_CHECK(md_analyze_line(ctx, off, &off, pivot_line, line));
        MD_CHECK(md_process_line(ctx, &pivot_line, line));
    }

    MD_CHECK(md_end_current_block(ctx));

    /* 정의를 모두 모은 뒤부터는 레이블로 해당 정의를 바로 검색할 수 있다. */
    MD_CHECK(md_build_ref_def_hashtable(ctx));
    if(ctx->parser.flags & MD_FLAG_FOOTNOTES)
        MD_CHECK(md_build_footnote_def_hashtable(ctx));

    /* 마지막 줄 뒤에 열린 채 남은 컨테이너를 모두 닫는다. */
    MD_CHECK(md_leave_child_containers(ctx, 0));
    /* 문서 끝의 빈 줄도 반영한 뒤 저장한 블록을 순회한다. */
    MD_CHECK(md_flush_blank_lines(ctx));
    MD_CHECK(md_process_all_blocks(ctx));

    /* 본문에 등장한 각주만 첫 인용 순서대로 출력한다. */
    if(ctx->parser.flags & MD_FLAG_FOOTNOTES)
        MD_CHECK(md_process_footnote_defs(ctx));

    MD_LEAVE_BLOCK(MD_BLOCK_DOC, NULL);

abort:

#if 0
    /* 현재는 꺼 둔 메모리 사용 통계 출력 코드다. */
    {
        char buffer[256];
        sprintf(buffer, "Alloced %u bytes for block buffer.",
                    (unsigned)(ctx->alloc_block_bytes));
        MD_LOG(buffer);

        sprintf(buffer, "Alloced %u bytes for containers buffer.",
                    (unsigned)(ctx->alloc_containers * sizeof(MD_CONTAINER)));
        MD_LOG(buffer);

        sprintf(buffer, "Alloced %u bytes for marks buffer.",
                    (unsigned)(ctx->alloc_marks * sizeof(MD_MARK)));
        MD_LOG(buffer);

        sprintf(buffer, "Alloced %u bytes for aux. buffer.",
                    (unsigned)(ctx->alloc_buffer * sizeof(MD_CHAR)));
        MD_LOG(buffer);
    }
#endif

    return ret;
}


/*************************************
 *** 외부에서 호출하는 파서 진입점 ***
 *************************************/

/* md_parse() 한 번이 문서 하나를 처리한다. 전체 흐름은 md_process_doc()에서 시작해 줄
 * 분석, 블록 구성, 인라인 해석, 콜백 호출 순으로 따라가면 된다. */
int
md_parse(const MD_CHAR* text, MD_SIZE size, const MD_PARSER* parser, void* userdata)
{
    MD_CTX ctx;
    int i;
    int ret;

    if(parser->abi_version != 0) {
        if(parser->debug_log != NULL)
            parser->debug_log("Unsupported abi_version.", userdata);
        return -1;
    }

    /* 입력과 콜백을 묶고 플래그에 따라 들여쓰기 기준과 인라인 후보 문자를 정한다. */
    memset(&ctx, 0, sizeof(MD_CTX));
    ctx.text = text;
    ctx.size = size;
    memcpy(&ctx.parser, parser, sizeof(MD_PARSER));
    ctx.userdata = userdata;
    ctx.code_indent_offset = (ctx.parser.flags & MD_FLAG_NOINDENTEDCODEBLOCKS) ? (OFF)(-1) : 4;
    md_build_mark_char_map(&ctx);
    ctx.ref_def_hashtable.def_size = sizeof(MD_REF_DEF);
    ctx.max_ref_def_output = 16 * MIN(size, (MD_SIZE)(1024 * 1024 / 16));
    ctx.footnote_hashtable.def_size = sizeof(MD_FOOTNOTE_DEF);

    /* 인덱스 0도 유효하므로 비어 있는 스택과 목록은 -1로 초기화한다. */
    for(i = 0; i < (int) SIZEOF_ARRAY(ctx.opener_stacks); i++)
        ctx.opener_stacks[i].top = -1;
    ctx.ptr_stack.top = -1;
    ctx.unresolved_link_head = -1;
    ctx.unresolved_link_tail = -1;
    ctx.table_cell_boundaries_head = -1;
    ctx.table_cell_boundaries_tail = -1;

    /* 문서 전체를 읽어 사용자 콜백으로 전달한다. */
    ret = md_process_doc(&ctx);

    /* 성공, 콜백 중단, 내부 오류 모두 이 경로에서 작업용 메모리를 해제한다. */
    md_free_ref_defs(&ctx);
    md_free_footnote_defs(&ctx);
    free(ctx.buffer);
    free(ctx.marks);
    free(ctx.block_bytes);
    free(ctx.containers);

    return ret;
}
