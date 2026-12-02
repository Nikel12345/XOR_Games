# Площадки для запуска подсистем движка по отдельности.
# Каждый сценарий — свой .cpp; main решает, что именно запустить.
set(SANDBOX_SRC
    src/QueueRaceProbe.cpp
)

# Цель без исходников CMake не создаёт, поэтому пустая песочница цели не заводит.
if(NOT SANDBOX_SRC)
    return()
endif()

add_executable(Sandbox)
target_sources(Sandbox PRIVATE ${SANDBOX_SRC})
source_group("Source" FILES ${SANDBOX_SRC})

# Свои заголовки песочницы. Публичный API движка и его PUBLIC-зависимости
# (glm, SDL3_image, а после правки в engine — и SDL3) приходят транзитивно от Engine.
target_include_directories(Sandbox PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${CMAKE_CURRENT_SOURCE_DIR}/src
)

target_link_libraries(Sandbox PRIVATE Engine)

# ЗОНД: вердикт автовекторизации по каждому циклу (info C5001/C5002 + код причины).
target_compile_options(Sandbox PRIVATE /Qvec-report:2)

# PCH: только std/SDL/glm — Sandbox дергает подсистемы точечно, Engine.h ему не нужен.
target_precompile_headers(Sandbox PRIVATE [["PCH.h"]])

set_target_properties(Sandbox PROPERTIES
    VS_DEBUGGER_WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/../game"
)

# DLL рядом с exe, иначе Sandbox.exe соберётся, но не запустится.
copy_runtime_dlls(Sandbox)