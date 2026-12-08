// Separate translation unit bridging C-ABI plot calls to ImPlot.
// Compiled into parnote_plot and linked only into the GUI binary.

#include "imgui.h"
#include "implot.h"
#include "parnote_plot.h"

static void plot_ref_line(char const *label, double t0, double t1, double y)
{
    double xs[2] = {t0, t1};
    double ys[2] = {y, y};
    ImPlot::PlotLine(label, xs, ys, 2);
}

extern "C" void parnote_plot_init(void)
{
    ImPlot::CreateContext();
}

extern "C" void parnote_plot_destroy(void)
{
    ImPlot::DestroyContext();
}

extern "C" void parnote_plot_oracle(char const *id, double const *ts, double const *spot,
                                    double const *ma, double const *rr_pct, int count)
{
    if (!id || count <= 0 || !ts) {
        ImGui::TextDisabled("No oracle history yet.");
        return;
    }
    if (ImPlot::BeginPlot(id, ImVec2(-1, 220))) {
        ImPlot::SetupAxes("Time (s)", "Price", ImPlotAxisFlags_AutoFit, ImPlotAxisFlags_AutoFit);
        ImPlot::SetupAxis(ImAxis_Y2, "RR (%)", ImPlotAxisFlags_AuxDefault | ImPlotAxisFlags_AutoFit);
        if (spot) {
            ImPlot::SetAxes(ImAxis_X1, ImAxis_Y1);
            ImPlot::PlotLine("Spot", ts, spot, count);
        }
        if (ma) {
            ImPlot::SetAxes(ImAxis_X1, ImAxis_Y1);
            ImPlot::PlotLine("MA", ts, ma, count);
        }
        double t0 = ts[0];
        double t1 = count > 1 ? ts[count - 1] : t0 + 1.0;
        if (t1 <= t0) {
            t1 = t0 + 1.0;
        }
        ImPlot::SetAxes(ImAxis_X1, ImAxis_Y2);
        if (rr_pct) {
            ImPlot::PlotLine("Reserve Ratio %", ts, rr_pct, count);
        }
        plot_ref_line("RR 400%", t0, t1, 400.0);
        plot_ref_line("RR 800%", t0, t1, 800.0);
        ImPlot::EndPlot();
    }
}

// The Y-axis is held to [y_lo, y_hi], the observed heights' bounds
// (parnote_height_bounds), never auto-fitted down to 0.
extern "C" void parnote_plot_heights(char const *id, double const *ts, double const *a_h,
                                     double const *b_h, int count, double y_lo, double y_hi)
{
    if (!id || count <= 0 || !ts) {
        ImGui::TextDisabled("No height samples yet.");
        return;
    }
    if (ImPlot::BeginPlot(id, ImVec2(-1, 200))) {
        ImPlot::SetupAxes("Time (s)", "Height", ImPlotAxisFlags_AutoFit, ImPlotAxisFlags_None);
        if (y_hi > y_lo) {
            ImPlot::SetupAxisLimits(ImAxis_Y1, y_lo, y_hi, ImPlotCond_Always);
        }
        if (a_h) {
            ImPlot::PlotLine("Node A", ts, a_h, count);
        }
        if (b_h) {
            ImPlot::PlotLine("Node B", ts, b_h, count);
        }
        ImPlot::EndPlot();
    }
}

extern "C" void parnote_plot_spreads(char const *id, double const *ts, double const *bid_bps,
                                     double const *ask_bps, int count)
{
    if (!id || count <= 0 || !ts) {
        ImGui::TextDisabled("No spread samples yet.");
        return;
    }
    if (ImPlot::BeginPlot(id, ImVec2(-1, 200))) {
        ImPlot::SetupAxes("Time (s)", "Spread (bps)", ImPlotAxisFlags_AutoFit, ImPlotAxisFlags_AutoFit);
        if (bid_bps) {
            ImPlot::PlotLine("Bid bps", ts, bid_bps, count);
        }
        if (ask_bps) {
            ImPlot::PlotLine("Ask bps", ts, ask_bps, count);
        }
        ImPlot::EndPlot();
    }
}
