# EasyNOR Core
add_library(enor STATIC src/enor.c)
target_include_directories(enor PUBLIC include)
lz_enable_warnings(enor)

# EasyNOR Port
add_library(enor_port STATIC port/enor_port.c)
target_include_directories(enor_port PUBLIC port)
target_link_libraries(enor_port PUBLIC enor PRIVATE platform_board platform_port threadx)
lz_enable_warnings(enor_port)
