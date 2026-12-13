add_library(ekv STATIC
    src/ekv.c
    src/ekv_compact.c
    src/ekv_log.c
    backend/ekv_backend_ram.c
    backend/ekv_backend_nor.c
)

target_include_directories(ekv PUBLIC
    include
    backend
)

target_link_libraries(ekv PUBLIC enor)
lz_enable_warnings(ekv)
