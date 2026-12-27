/* The reading of IES files (flux-render/ies.h), against values worked out by hand. */

#include "flux-render/ies.h"

#include <cstdio>

using flux::render::IesProfile;

static int failures = 0;

static void near_(const char *what, double got, double wanted, double off = 0.01)
{
    if (std::abs(got - wanted) <= off)
        return;
    ++failures;
    std::printf("FAILED %s: %.4f, wanted %.4f\n", what, got, wanted);
}

static void holds(const char *what, bool is)
{
    if (!is) {
        ++failures;
        std::printf("FAILED %s\n", what);
    }
}

/* Along vertical angle v and horizontal angle h of a type C file, degrees. */
static double at(const IesProfile &p, double v, double h)
{
    constexpr double r = 3.14159265358979 / 180;
    return p.at(float(std::sin(v * r) * std::cos(h * r)), float(std::sin(v * r) * std::sin(h * r)), float(std::cos(v * r)));
}

int main()
{
    std::string why;
    /* Round: one plane, commas and lines anywhere, CRLF. */
    const auto round = IesProfile::parse("IESNA:LM-63-2002\r\n[TEST] none\r\nTILT=NONE\r\n1 1000 1.0 4 1 1 2 0 0 0\r\n1.0 1.0 10\r\n"
                                         "0, 30 60\r\n 90\r\n0\r\n1000 5.0E2,250 0\r\n", "round.ies", &why);
    holds("round is read", round != nullptr);
    if (round) {
        near_("peak", round->peak, 1000);
        near_("round 0", at(*round, 0, 0), 1);
        near_("round 15", at(*round, 15, 200), 0.75);
        near_("round 60", at(*round, 60, 77), 0.25);
        near_("round 120", at(*round, 120, 0), 0);
        near_("round high", round->high * 57.29578, 90, 0.6);
        near_("round reach", round->reach * 57.29578, 78, 0.6);
        near_("table start", round->table[0], 1);
        near_("table size", double(round->table.size()), 72 * 180);
    }
    /* A quarter, given for 0, 45 and 90. */
    const std::string head = "IESNA91\nTILT=NONE\n1 -1 1 ";
    const auto quarter = IesProfile::parse(head + "2 3 1 2 0 0 0 1 1 5\n0 90\n0 45 90\n100 100 100 50 100 0", "q", &why);
    holds("quarter is read", quarter != nullptr);
    if (quarter) {
        near_("quarter 0", at(*quarter, 90, 0), 1);
        near_("quarter 45", at(*quarter, 90, 45), 0.5);
        near_("quarter 90", at(*quarter, 90, 90), 0);
        near_("quarter 135", at(*quarter, 90, 135), 0.5);
        near_("quarter 180", at(*quarter, 90, 180), 1);
        near_("quarter 247.5", at(*quarter, 90, 247.5), 0.25);
        near_("quarter 315", at(*quarter, 90, 315), 0.5);
    }
    /* Halves, from 0 and from 90. */
    const auto half = IesProfile::parse(head + "2 3 1 2 0 0 0 1 1 5\n0 90\n0 90 180\n100 100 100 50 100 0", "h", &why);
    holds("half is read", half != nullptr);
    if (half) {
        near_("half 90", at(*half, 90, 90), 0.5);
        near_("half 270", at(*half, 90, 270), 0.5);
        near_("half 180", at(*half, 90, 180), 0);
        near_("half 315", at(*half, 90, 315), 0.75);
    }
    const auto side = IesProfile::parse(head + "2 3 1 2 0 0 0 1 1 5\n0 90\n90 180 270\n100 100 100 50 100 0", "s", &why);
    holds("side is read", side != nullptr);
    if (side) {
        near_("side 90", at(*side, 90, 90), 1);
        near_("side 0", at(*side, 90, 0), 0.5);
        near_("side 45", at(*side, 90, 45), 0.75);
        near_("side 270", at(*side, 90, 270), 0);
        near_("side 315", at(*side, 90, 315), 0.25);
    }
    /* All around, without 360: it closes. */
    const auto whole = IesProfile::parse(head + "2 4 1 2 0 0 0 1 1 5\n0 90\n0 90 180 270+\n", "w", &why);
    holds("a damaged angle is refused", !whole);
    const auto open = IesProfile::parse(head + "2 4 1 2 0 0 0 1 1 5\n0 90\n0 90 180 270\n100 100 100 0 100 0 100 0", "o", &why);
    const auto turn = IesProfile::parse(head + "2 5 1 2 0 0 0 1 1 5\n0 90\n0 90 180 270 360\n100 100 100 0 100 0 100 0 100 100", "t", &why);
    holds("whole turn is read", open && turn);
    if (turn)
        near_("turn 315", at(*turn, 90, 315), 0.5);
    /* Up only: nothing below, and the span starts there. */
    const auto up = IesProfile::parse(head + "3 1 1 2 0 0 0 1 1 5\n90 135 180\n0\n0 100 100", "u", &why);
    holds("up is read", up != nullptr);
    if (up) {
        near_("up 45", at(*up, 45, 0), 0);
        near_("up 180", at(*up, 180, 0), 1);
        near_("up low", up->low * 57.29578, 90, 0.6);
    }
    /* Type B, a floodlight: V up and down, H to the sides, halves mirrored. */
    const auto flood = IesProfile::parse(head + "3 2 2 2 0 0 0 1 1 5\n-45 0 45\n0 45\n0 100 100 0 50 50", "b", &why);
    holds("type B is read", flood != nullptr);
    if (flood) {
        near_("B middle", flood->at(0, 0, 1), 1);
        near_("B right", flood->at(0.70710678f, 0, 0.70710678f), 0.5);
        near_("B left", flood->at(-0.70710678f, 0, 0.70710678f), 0.5);
        near_("B down", flood->at(0, 1, 1), 1);
        near_("B up", flood->at(0, -1, 1), 0);
        near_("B outside", flood->at(0, 0, -1), 0);
    }
    /* TILT=INCLUDE is passed over. */
    const auto tilted = IesProfile::parse("A\nTILT=INCLUDE\n1\n2\n0 90\n1 0.5\n1 1 1 2 1 1 2 0 0 0 1 1 5\n0 90\n0\n10 5", "i", &why);
    holds("TILT=INCLUDE is read", tilted != nullptr);
    if (tilted)
        near_("tilted 90", at(*tilted, 90, 0), 0.5);
    /* What is no profile. */
    for (const char *bad : {"", "hello", "TILT=NONE", "TILT=NONE\n1 1 1 2 1 1 2 0 0 0 1 1 5\n0 90\n0\n10",
                            "TILT=NONE\n1 1 1 2 1 1 2 0 0 0 1 1 5\n90 0\n0\n10 5", "TILT=NONE\n1 1 1 2 1 1 2 0 0 0 1 1 5\n0 90\n0\n0 0",
                            "TILT=NONE\n1 1 1 1e9 1e9 1 2 0 0 0 1 1 5\n", "TILT=NONE\n1 1 1 nan 1 1 2 0 0 0 1 1 5\n"}) {
        why.clear();
        holds(bad, !IesProfile::parse(bad, "bad", &why) && !why.empty());
    }
    holds("one file is one profile", IesProfile::shared(round->text, "a") == IesProfile::shared(round->text, "a") ||
                                         IesProfile::shared(round->text, "a")->id == round->id);
    /* What the raster shader takes stays near the file. */
    if (round) {
        const auto grid = round->grid(16, 64);
        double most = 0;
        for (int j = 0; j < 63; ++j) {
            const double angle = (round->low + (round->high - round->low) * (j + 0.5) / 63) * 57.29578;
            most = std::max(most, std::abs((grid[j] + grid[j + 1]) / 2 - at(*round, angle, 0)));
        }
        near_("16 x 64 grid", most, 0, 0.01);
    }
    std::printf(failures ? "%d failed\n" : "IES: all passed\n", failures);
    return failures != 0;
}
