# Interactive end-to-end suite. See scripts/e2e/run-e2e.sh and test/e2e/README (header of e2elib.py).
#
# The runner compiles its own input-injection helper (test/e2e/xopp-inject.c), drives a private headless `cage`
# compositor, injects real pointer/keyboard events via zwlr_virtual_pointer_v1 / zwp_virtual_keyboard_v1 and asserts on
# saved .xopp files and compositor screenshots. Exit code 77 (missing tools) is reported as SKIPPED by ctest.
find_package(Python3 COMPONENTS Interpreter)

if (Python3_FOUND)
  # Any failing scenario (an application bug) or harness ERROR fails this ctest entry. Append --allow-fail to the
  # command to tolerate FAILs and only fail on harness ERRORs.
  add_test(NAME e2e-interactive
    COMMAND ${PROJECT_SOURCE_DIR}/scripts/e2e/run-e2e.sh ${PROJECT_BINARY_DIR} "")
  set_tests_properties(e2e-interactive PROPERTIES
    LABELS e2e
    TIMEOUT 3600
    SKIP_RETURN_CODE 77)
endif ()
