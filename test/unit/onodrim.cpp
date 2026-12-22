#define TTS_MAIN
#include <onodrim/onodrim.hpp>
#include <tts/tts.hpp>

TTS_CASE("onodrim.hpp - self-contained, brings kumi and EVE in") {
  kumi::tuple t{1, 2.5};
  TTS_EQUAL(kumi::get<0>(t), 1);
  TTS_EQUAL(eve::wide<float>{2.f}.get(0), 2.f);
};
