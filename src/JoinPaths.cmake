# 여러 경로 조각을 하나로 합치는 CMake 함수다.
#
# SPDX-License-Identifier: (MIT OR CC0-1.0)
# Copyright 2020 Jan Tojnar
# https://github.com/jtojnar/cmake-snips
#
# Python의 os.path.join과 같은 방식으로 경로를 합친다.
# https://docs.python.org/3.7/library/os.path.html#os.path.join
# Windows 경로 형식은 지원하지 않는다.
function(join_paths joined_path first_path_segment)
    set(temp_path "${first_path_segment}")
    foreach(current_segment IN LISTS ARGN)
        if(NOT ("${current_segment}" STREQUAL ""))
            # 절대 경로가 나타나면 앞에서 쌓은 경로를 버리고 그 위치부터 새로 시작한다.
            if(IS_ABSOLUTE "${current_segment}")
                set(temp_path "${current_segment}")
            else()
                set(temp_path "${temp_path}/${current_segment}")
            endif()
        endif()
    endforeach()
    # 호출한 쪽에서 지정한 변수에 결과를 돌려준다.
    set(${joined_path} "${temp_path}" PARENT_SCOPE)
endfunction()
