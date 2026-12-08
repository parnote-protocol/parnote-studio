#pragma once

#ifdef __cplusplus
extern "C" {
#endif

void parnote_plot_init(void);
void parnote_plot_destroy(void);
void parnote_plot_oracle(char const *id, double const *ts, double const *spot,
                         double const *ma, double const *rr_pct, int count);
void parnote_plot_heights(char const *id, double const *ts, double const *a_h,
                          double const *b_h, int count, double y_lo, double y_hi);
void parnote_plot_spreads(char const *id, double const *ts, double const *bid_bps,
                          double const *ask_bps, int count);

#ifdef __cplusplus
}
#endif
