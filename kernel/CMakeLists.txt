add_executable(Happysticks main.c)
target_include_directories(Happysticks PRIVATE ..)
target_link_libraries(Happysticks PRIVATE
  taihenForKernel_stub
  SceCtrlForDriver_stub
  SceIofilemgrForDriver_stub
  SceLibKernel_stub
  SceSysmemForDriver_stub
  SceSysrootForKernel_stub
  SceThreadmgrForDriver_stub
  k
  gcc
)
set_target_properties(Happysticks PROPERTIES LINK_FLAGS "-nostdlib")

set(exports "${CMAKE_CURRENT_SOURCE_DIR}/Happysticks.yml")
vita_create_self(Happysticks.skprx Happysticks CONFIG "${exports}")
vita_create_stubs(happysticks_stubs Happysticks "${exports}" KERNEL)
