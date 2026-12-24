idf_component_register(
  SRCS "host.c"
  INCLUDE_DIRS "."
  PRIV_REQUIRES pocket_app k151_io quickjs-ng esp_timer heap freertos log)
set(worker "${POCKETJS_ROOT}/engine/worker")
target_sources(${COMPONENT_LIB} PRIVATE
  "${worker}/src/worker.c" "${worker}/src/quickjs.c"
  "${worker}/src/quickjs_ui.c" "${worker}/src/runner.c")
target_include_directories(${COMPONENT_LIB} PRIVATE "${worker}/include")
