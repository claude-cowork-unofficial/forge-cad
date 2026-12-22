cmake_minimum_required(VERSION 3.21)
project(ForgeCAD VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets OpenGL OpenGLWidgets Svg Concurrent)
find_package(OpenCASCADE REQUIRED)

set(SOURCES
  src/main.cpp
  src/Expr.cpp
  src/Kernel.cpp
  src/Sketch2D.cpp
  src/UiKit.cpp
  src/Overlay.cpp
  src/SceneObjs.cpp
  src/Sketcher.cpp
  src/ToolsSketch.cpp
  src/ToolsParts.cpp
  src/ToolsInspect.cpp
  src/ToolsSim.cpp
  src/Solids.cpp
  src/Mesh.cpp
  src/Fea.cpp
  src/Aero.cpp
  src/Doc.cpp
  src/GlBridge.cpp
  src/Viewer.cpp
  src/MainWindow.cpp
  src/Settings.cpp
  src/Theme.cpp
  src/SelfTest.cpp
  resources/forge.qrc
)

if(APPLE)
  set(MACOSX_BUNDLE_ICON_FILE ForgeCAD.icns)
  set(ICON_FILE ${CMAKE_CURRENT_SOURCE_DIR}/resources/ForgeCAD.icns)
  set_source_files_properties(${ICON_FILE} PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
  list(APPEND SOURCES ${ICON_FILE})
endif()
if(WIN32)
  list(APPEND SOURCES resources/forge.rc)
endif()

# the solvers are plain number crunching: let the compiler go all out
if(MSVC)
  set_source_files_properties(src/Fea.cpp src/Aero.cpp PROPERTIES COMPILE_OPTIONS "/O2;/fp:fast")
else()
  set_source_files_properties(src/Fea.cpp src/Aero.cpp PROPERTIES COMPILE_OPTIONS "-O3;-ffast-math;-fno-finite-math-only")
endif()
find_package(Threads REQUIRED)

add_executable(ForgeCAD WIN32 MACOSX_BUNDLE ${SOURCES})

# only the OpenCascade toolkits we use (names changed in 7.8: STEP moved into TKDESTEP)
set(OCC_WANTED TKernel TKMath TKG2d TKG3d TKGeomBase TKBRep TKGeomAlgo TKTopAlgo TKPrim TKBO TKBool TKShHealing
  TKMesh TKFillet TKOffset TKFeat TKHLR TKService TKV3d TKOpenGl TKLCAF TKCAF TKCDF TKVCAF TKXCAF TKXSBase TKRWMesh
  TKDESTEP TKDESTL TKSTEP TKSTEPBase TKSTEPAttr TKSTEP209 TKXDESTEP TKSTL)
set(OCC_LIBS "")
foreach(t ${OCC_WANTED})
  if(TARGET ${t})
    list(APPEND OCC_LIBS ${t})
  endif()
endforeach()
message(STATUS "OpenCascade ${OpenCASCADE_VERSION}: ${OCC_LIBS}")

target_include_directories(ForgeCAD PRIVATE ${OpenCASCADE_INCLUDE_DIR} src)
target_link_libraries(ForgeCAD PRIVATE
  Qt6::Core Qt6::Gui Qt6::Widgets Qt6::OpenGL Qt6::OpenGLWidgets Qt6::Svg Qt6::Concurrent
  ${OCC_LIBS} Threads::Threads)

if(DEFINED ENV{GITHUB_SHA})
  string(SUBSTRING "$ENV{GITHUB_SHA}" 0 7 FORGE_SHA)
  set_source_files_properties(src/SelfTest.cpp PROPERTIES COMPILE_DEFINITIONS "FORGE_BUILD=\"${FORGE_SHA}\"")
endif()

if(WIN32)
  target_link_libraries(ForgeCAD PRIVATE opengl32)
  target_compile_definitions(ForgeCAD PRIVATE NOMINMAX _USE_MATH_DEFINES WNT)
  if(MSVC)
    target_compile_options(ForgeCAD PRIVATE /bigobj /utf-8)
  endif()
endif()

set_target_properties(ForgeCAD PROPERTIES
  MACOSX_BUNDLE_BUNDLE_NAME "Forge CAD"
  MACOSX_BUNDLE_GUI_IDENTIFIER "app.forgecad.ForgeCAD"
  MACOSX_BUNDLE_BUNDLE_VERSION ${PROJECT_VERSION}
  MACOSX_BUNDLE_SHORT_VERSION_STRING ${PROJECT_VERSION}
  MACOSX_BUNDLE_INFO_PLIST ${CMAKE_CURRENT_SOURCE_DIR}/resources/Info.plist.in
  OUTPUT_NAME ForgeCAD)

install(TARGETS ForgeCAD BUNDLE DESTINATION . RUNTIME DESTINATION bin)

# engine tests: cmake --build build --target kernel_test && build/kernel_test
add_executable(kernel_test EXCLUDE_FROM_ALL tests/kernel_test.cpp src/Kernel.cpp src/Sketch2D.cpp src/Solids.cpp src/Mesh.cpp resources/forge.qrc)
target_include_directories(kernel_test PRIVATE ${OpenCASCADE_INCLUDE_DIR} src)
target_link_libraries(kernel_test PRIVATE Qt6::Core Qt6::Gui ${OCC_LIBS})

add_executable(sim_test EXCLUDE_FROM_ALL tests/sim_test.cpp src/Kernel.cpp src/Sketch2D.cpp src/Solids.cpp src/Mesh.cpp src/Fea.cpp src/Aero.cpp)
target_include_directories(sim_test PRIVATE ${OpenCASCADE_INCLUDE_DIR} src)
target_link_libraries(sim_test PRIVATE Qt6::Core Qt6::Gui ${OCC_LIBS} Threads::Threads)
