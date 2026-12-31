add_executable(
  SerializationCxxTests
  TestSerialization.cpp TestProtocol.cpp TestFpmlSerialization.cpp
  TestDelimitedSerialization.cpp TestXmlDocument.cpp
)
target_link_libraries(
  SerializationCxxTests
  PRIVATE Serialization::Serialization
          Serialization::Core
          Serialization::Json
          Serialization::Xml
          Serialization::Binary
          Serialization::Delimited
          GTest::gtest_main
          GTest::gmock
          GTest::gmock
          GTest::gmock
)
if(SERIALIZATION_ENABLE_CLANGTIDY)
  xsigma_target_clang_tidy(SerializationCxxTests ${SERIALIZATION_ENABLE_FIX})
endif()
if(MSVC)
  # The typed-test suite instantiates every case over 5 backends, which exceeds
  # MSVC's default per-object COFF section limit on Debug builds.
  target_compile_options(SerializationCxxTests PRIVATE /bigobj)
endif()
# coverage-tool's Clang backend looks for the test binary under bin/ (and
# bin/<Config> on multi-config generators) to pair with libSerialization.* — see
# coverage.toml.
set_target_properties(
  SerializationCxxTests PROPERTIES RUNTIME_OUTPUT_DIRECTORY
                                   "${CMAKE_BINARY_DIR}/bin/$<CONFIG>"
)
include(GoogleTest)
gtest_discover_tests(SerializationCxxTests DISCOVERY_MODE PRE_TEST)
