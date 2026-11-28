project(SoundDrv C CXX)

set(SRC_FILES
  "AmigaAudio.cpp"
)
if(AMIGA AND UE_AMIGA_NO_SDL)
  # Native AHI mixer instead of SDL audio + SDL_mixer.
  list(APPEND SRC_FILES "AmigaAHI.c")
endif()

add_library(${PROJECT_NAME} ${LIB_TYPE} ${SRC_FILES})

target_include_directories(${PROJECT_NAME}
  PUBLIC
  ${CMAKE_CURRENT_SOURCE_DIR}/Inc
  PRIVATE
  ${CMAKE_CURRENT_SOURCE_DIR}/Src
  ${SDL2_INCLUDE_DIR}
  ${AMIGA_SDK_ROOT}/include/SDL
  ${AMIGA_SDK_ROOT}/include
)

target_link_libraries(${PROJECT_NAME} Engine Core)

if(AMIGA AND UE_AMIGA_NO_SDL)
  target_compile_definitions(${PROJECT_NAME} PRIVATE UE_AMIGA_NATIVE_AUDIO)
  target_link_libraries(${PROJECT_NAME}
    "${AMIGA_SDK_ROOT}/lib/libmodplug.a")
elseif(AMIGA)
  target_link_libraries(${PROJECT_NAME}
    "${AMIGA_SDK_ROOT}/lib/libSDL_mixer.a"
    "${AMIGA_SDK_ROOT}/lib/libmodplug.a")
endif()

target_compile_definitions(${PROJECT_NAME} PRIVATE SOUNDDRV_EXPORTS UPACKAGE_NAME=${PROJECT_NAME})
