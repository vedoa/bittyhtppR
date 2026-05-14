#include <R.h>
#include <Rinternals.h>
#include <R_ext/Rdynload.h>

/* Declarations for .Call entry points */
extern SEXP c_start_server(SEXP port, SEXP handlers_env);
extern SEXP c_poll_server(SEXP n);
extern SEXP c_stop_server(void);

/* Registration table */
static const R_CallMethodDef CallEntries[] = {
  {"c_start_server", (DL_FUNC) &c_start_server, 2},
  {"c_poll_server",  (DL_FUNC) &c_poll_server,  1},
  {"c_stop_server",  (DL_FUNC) &c_stop_server,  0},
  {NULL, NULL, 0}
};

/* Initialization hook */
void R_init_bittyhttpR(DllInfo *dll)
{
  R_registerRoutines(dll, NULL, CallEntries, NULL, NULL);
  R_useDynamicSymbols(dll, FALSE);
}
