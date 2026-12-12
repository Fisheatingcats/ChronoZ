cmake_minimum_required(VERSION 3.20.0)

list(APPEND BOARD_ROOT ${CMAKE_CURRENT_SOURCE_DIR})
list(APPEND ZEPHYR_EXTRA_MODULES ${CMAKE_CURRENT_SOURCE_DIR})

find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(ChronoZ)

target_include_directories(app PRIVATE
	src
	src/app/ui
	src/service/include
)

target_sources(app PRIVATE
	src/main.c
	src/service/storage_svc.c
	src/service/watch_svc.c
	src/app/ui/ui_manager.c
	src/app/ui/watchfaces/wf_view.c
	src/app/ui/screens/scr_factory.c
	src/app/ui/screens/scr_touch_cal.c
	src/app/ui/fonts/cz_font_num_80.c
	src/app/ui/fonts/cz_font_num_92_light.c
	src/app/ui/fonts/cz_font_num_28.c
	src/app/ui/fonts/cz_font_zh_28.c
	src/app/ui/fonts/cz_font_zh_16.c
)
