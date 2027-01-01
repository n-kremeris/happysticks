add_executable(HappysticksApp main.c stick_plot.c installer.c tai_config.c)
target_include_directories(HappysticksApp PRIVATE ..)
target_link_libraries(HappysticksApp PRIVATE
  vita2d
  SceAppMgr_stub
  SceCommonDialog_stub
  SceCtrl_stub
  SceDisplay_stub
  SceGxm_stub
  SceIofilemgr_stub
  ScePgf_stub
  ScePower_stub
  SceSysmodule_stub
  m
)

vita_create_self(eboot.bin HappysticksApp UNSAFE)

# Keep the app launchable when the kernel plugin's syscall library is missing.
add_executable(HappysticksBridge bridge.c)
target_include_directories(HappysticksBridge PRIVATE ..)
add_dependencies(HappysticksBridge happysticks_stubs)
target_link_libraries(HappysticksBridge PRIVATE "${PROJECT_BINARY_DIR}/kernel/libHappysticks_stub.a")
set_target_properties(HappysticksBridge PROPERTIES LINK_FLAGS "-nostdlib -Wl,-e,module_start")
vita_create_self(HappysticksBridge.suprx HappysticksBridge CONFIG bridge.yml UNSAFE)

vita_create_vpk(Happysticks.vpk HPSTK0001 eboot.bin VERSION 01.05 NAME Happysticks
  FILE "${CMAKE_CURRENT_BINARY_DIR}/HappysticksBridge.suprx.out" module/HappysticksBridge.suprx
  FILE "${PROJECT_BINARY_DIR}/kernel/Happysticks.skprx.out" module/Happysticks.skprx
  FILE LICENSE-MPL-2.0.txt licenses/LICENSE-MPL-2.0.txt
  FILE stick_plot.c licenses/stick_plot.c
  FILE stick_plot.h licenses/stick_plot.h
)
if(TARGET Happysticks.vpk-vpk)
  add_dependencies(Happysticks.vpk-vpk HappysticksBridge.suprx-self Happysticks.skprx-self)
else()
  add_dependencies(Happysticks.vpk HappysticksBridge.suprx Happysticks.skprx)
endif()
