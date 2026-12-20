#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "engine/LoadMeter.h"
#include "RtSafety.h"

using namespace mv;

/**
    §4.5 y FR-28: la carga de un bloque es lo que tardó frente a lo que dura,
    la UI ve el bloque más caro desde su última lectura, y lo que no cabe en
    su presupuesto es un xrun.
*/
TEST_CASE ("LoadMeter mide la carga frente al presupuesto del bloque", "[engine][meter][m6]")
{
    LoadMeter meter;
    // 512 muestras a 48 kHz duran 10.67 ms.
    meter.record (0.004, 512, 48000.0);
    meter.record (0.008, 512, 48000.0);
    meter.record (0.002, 512, 48000.0);

    const auto peak = meter.takePeak();
    CHECK_THAT (peak.load, Catch::Matchers::WithinAbs (0.75, 1.0e-4));
    CHECK_THAT (peak.micros, Catch::Matchers::WithinAbs (8000.0, 0.1));
    CHECK (meter.takePeak().load == 0.0f);
    CHECK (meter.getXruns() == 0);
}

TEST_CASE ("LoadMeter cuenta los bloques que no caben como xruns", "[engine][meter][m6]")
{
    LoadMeter meter;
    meter.record (0.011, 512, 48000.0);
    meter.record (0.010, 512, 48000.0);
    meter.record (0.030, 512, 48000.0);

    CHECK (meter.getXruns() == 2);
    CHECK (meter.takePeak().load > 2.8f);
    CHECK (meter.getXruns() == 2);
}

TEST_CASE ("LoadMeter ignora un bloque vacio o sin tasa", "[engine][meter][m6]")
{
    LoadMeter meter;
    meter.record (0.5, 0, 48000.0);
    meter.record (0.5, 512, 0.0);
    CHECK (meter.takePeak().micros == 0.0f);
    CHECK (meter.getXruns() == 0);
}

TEST_CASE ("LoadMeter no asigna memoria", "[engine][meter][rt-safety]")
{
    LoadMeter meter;
    mv::test::ScopedAllocationTrap trap;
    meter.record (0.004, 512, 48000.0);
    REQUIRE (trap.count() == 0);
}
