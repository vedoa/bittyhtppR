#include <R.h>
#include <Rinternals.h>
#include <R_ext/Boolean.h>

#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* BittyHTTP vendored headers */
#include "WebServer.h"
#if defined(_WIN32) || defined(Windows_NT)
  // Windows-specific header
  #include "SocketsConWin.h"
#else
  // Unix/Linux/macOS header
  #include "SocketsCon.h"
#endif


/* .Call entry points */
SEXP c_start_server(SEXP port, SEXP handlers_env);
SEXP c_poll_server(SEXP n);
SEXP c_stop_server(void);

/* ------------------------------------------------------------------------- */
/* BittyHTTP-required hooks                                                   */
/* ------------------------------------------------------------------------- */

t_ElapsedTime ReadElapsedClock(void) {
  return (t_ElapsedTime)time(NULL);
}

/* ------------------------------------------------------------------------- */
/* Server context and globals                                                 */
/* ------------------------------------------------------------------------- */

typedef struct {
  int running;
  int started_socket_system;
  uint16_t port;
  int in_dispatch;         /* re-entrancy guard */
  int stop_requested;      /* stop requested during dispatch */
} server_ctx_t;

static SEXP g_server_xptr = NULL;

/* If you later want debug error bodies, flip this to 1 via an option hook */
static int g_debug_errors = 0;

/* ------------------------------------------------------------------------- */
/* Request token (stored in WSPageProp->FileID)                               */
/* ------------------------------------------------------------------------- */

typedef struct {
  char *uri;  /* includes optional query, e.g. "/path?x=1" */
} req_id_t;

static void free_req_id(req_id_t *id) {
  if (!id) return;
  free(id->uri);
  free(id);
}

/* ------------------------------------------------------------------------- */
/* Helpers                                                                    */
/* ------------------------------------------------------------------------- */

static server_ctx_t *get_ctx(void) {
  if (!g_server_xptr || g_server_xptr == R_NilValue) return NULL;
  return (server_ctx_t *)R_ExternalPtrAddr(g_server_xptr);
}

static SEXP get_handlers_env(void) {
  if (!g_server_xptr || g_server_xptr == R_NilValue) return R_NilValue;
  return R_ExternalPtrProtected(g_server_xptr);
}

static SEXP env_get(SEXP env, const char *key) {
  if (env == R_NilValue || TYPEOF(env) != ENVSXP || !key) return R_NilValue;
  SEXP sym = Rf_install(key);
  SEXP val = Rf_findVarInFrame(env, sym);
  if (val == R_UnboundValue) return R_NilValue;
  return val;
}

static const char *cstr_scalar_utf8(SEXP s, const char *fallback) {
  if (TYPEOF(s) != STRSXP || Rf_length(s) < 1) return fallback;
  SEXP el = STRING_ELT(s, 0);
  if (el == NA_STRING) return fallback;
  return Rf_translateCharUTF8(el);
}

/* Best-effort: get current error buffer text (may be empty) */
static const char *current_error_buf(void) {
#if defined(HAVE_DECL_R_CURERRORBUF) || defined(R_CURERRORBUF)
  return R_curErrorBuf();
#else
  return "";
#endif
}

/* ------------------------------------------------------------------------- */
/* Minimal response write                                                     */
/* ------------------------------------------------------------------------- */

static void send_response(struct WebServer *Web, int status_code,
                          const char *content_type, const char *body) {
  if (!Web) return;

  WS_SetHTTPStatusCode(Web, status_code);

  if (!content_type || content_type[0] == '\0') {
    content_type = "text/plain; charset=utf-8";
  }

  char header[256];
  snprintf(header, sizeof(header), "Content-Type: %s", content_type);
  WS_Header(Web, header);

  if (!body) body = "";
  WS_WriteWholeStr(Web, body);
}

/* ------------------------------------------------------------------------- */
/* Build req list                                                             */
/* ------------------------------------------------------------------------- */

static SEXP build_req_list(struct WebServer *Web, const char *uri_full) {
  SEXP req = PROTECT(Rf_allocVector(VECSXP, 4));
  SEXP nms = PROTECT(Rf_allocVector(STRSXP, 4));

  SET_STRING_ELT(nms, 0, Rf_mkChar("method"));
  SET_STRING_ELT(nms, 1, Rf_mkChar("path"));
  SET_STRING_ELT(nms, 2, Rf_mkChar("query_string"));
  SET_STRING_ELT(nms, 3, Rf_mkChar("body"));
  Rf_setAttrib(req, R_NamesSymbol, nms);

  const char *method = "UNKNOWN";
  if (Web) {
    if (Web->Req == e_ReqType_Get) method = "GET";
    else if (Web->Req == e_ReqType_Post) method = "POST";
  }
  SET_VECTOR_ELT(req, 0, Rf_mkString(method));

  const char *q = (uri_full ? strchr(uri_full, '?') : NULL);

  if (!uri_full) {
    SET_VECTOR_ELT(req, 1, Rf_mkString("/"));
    SET_VECTOR_ELT(req, 2, Rf_mkString(""));
  } else if (!q) {
    SET_VECTOR_ELT(req, 1, Rf_mkString(uri_full));
    SET_VECTOR_ELT(req, 2, Rf_mkString(""));
  } else {
    size_t path_len = (size_t)(q - uri_full);
    char *path = (char *)R_alloc(path_len + 1, 1);
    memcpy(path, uri_full, path_len);
    path[path_len] = '\0';

    SET_VECTOR_ELT(req, 1, Rf_mkString(path));
    SET_VECTOR_ELT(req, 2, Rf_mkString(q + 1));
  }

  /* MVP: body empty */
  SET_VECTOR_ELT(req, 3, Rf_mkString(""));

  UNPROTECT(2);
  return req;
}

/* ------------------------------------------------------------------------- */
/* Dispatch                                                                   */
/* ------------------------------------------------------------------------- */

static void dispatch_request(struct WebServer *Web, const char *uri_full) {
  server_ctx_t *ctx = get_ctx();
  SEXP handlers_env = get_handlers_env();

  if (!ctx || !ctx->running || handlers_env == R_NilValue) {
    send_response(Web, 503, "text/plain; charset=utf-8", "Server not running");
    return;
  }

  if (ctx->in_dispatch) {
    /* Prevent re-entrancy: handler calling poll_server() etc. */
    send_response(Web, 500, "text/plain; charset=utf-8", "Re-entrant dispatch not allowed");
    return;
  }

  ctx->in_dispatch = 1;

  /* Extract path from uri_full for lookup */
  const char *path = "/";
  char *tmp_path = NULL;

  if (uri_full && uri_full[0] == '/') {
    const char *q = strchr(uri_full, '?');
    if (!q) {
      path = uri_full;
    } else {
      size_t path_len = (size_t)(q - uri_full);
      tmp_path = (char *)R_alloc(path_len + 1, 1);
      memcpy(tmp_path, uri_full, path_len);
      tmp_path[path_len] = '\0';
      path = tmp_path;
    }
  }

  SEXP rec = env_get(handlers_env, path);
  if (rec == R_NilValue || TYPEOF(rec) != VECSXP) {
    ctx->in_dispatch = 0;
    send_response(Web, 404, "text/plain; charset=utf-8", "Not Found");
    return;
  }

  /* record = list(fun=..., content_type=...) */
  SEXP rec_names = Rf_getAttrib(rec, R_NamesSymbol);
  SEXP fun = R_NilValue;
  SEXP ctype = R_NilValue;

  if (TYPEOF(rec_names) == STRSXP) {
    for (R_xlen_t i = 0; i < Rf_xlength(rec); i++) {
      const char *nm = Rf_translateCharUTF8(STRING_ELT(rec_names, i));
      if (nm && strcmp(nm, "fun") == 0) fun = VECTOR_ELT(rec, i);
      else if (nm && strcmp(nm, "content_type") == 0) ctype = VECTOR_ELT(rec, i);
    }
  }

  if (fun == R_NilValue || !Rf_isFunction(fun)) {
    ctx->in_dispatch = 0;
    send_response(Web, 500, "text/plain; charset=utf-8", "Invalid handler");
    return;
  }

  SEXP req = PROTECT(build_req_list(Web, uri_full));
  SEXP call = PROTECT(Rf_lang2(fun, req));

  int err = 0;

  /*
    Use R_tryEvalSilent so handler errors do not automatically print.
    R_tryEvalSilent also executes via R_ToplevelExec; condition handlers
    outside won’t apply — acceptable for this boundary. [1](https://marlin-na.github.io/r-api/error-eval/)[2](https://github.com/tidyverse/dplyr/issues/2295)
  */
  SEXP ans = R_tryEvalSilent(call, R_GlobalEnv, &err);

  if (err) {
    UNPROTECT(2);

    if (g_debug_errors) {
      const char *msg = current_error_buf();
      if (!msg || msg[0] == '\0') msg = "Handler error";
      send_response(Web, 500, "text/plain; charset=utf-8", msg);
    } else {
      send_response(Web, 500, "text/plain; charset=utf-8", "Handler error");
    }

    ctx->in_dispatch = 0;

    /* If stop requested inside handler (once you add that hook), honor it */
    if (ctx->stop_requested) {
      /* nothing here; stop will occur after dispatch returns */
    }

    return;
  }

  if (TYPEOF(ans) != STRSXP || Rf_length(ans) < 1 || STRING_ELT(ans, 0) == NA_STRING) {
    UNPROTECT(2);
    send_response(Web, 500, "text/plain; charset=utf-8", "Handler must return character(1)");
    ctx->in_dispatch = 0;
    return;
  }

  const char *body = Rf_translateCharUTF8(STRING_ELT(ans, 0));
  const char *ct = cstr_scalar_utf8(ctype, "text/plain; charset=utf-8");

  UNPROTECT(2);
  send_response(Web, 200, ct, body);

  ctx->in_dispatch = 0;

  /* If a stop was requested during dispatch, it will be handled later */
}

/* ------------------------------------------------------------------------- */
/* BittyHTTP hooks: FS_*                                                      */
/* ------------------------------------------------------------------------- */

bool FS_GetFileProperties(const char *Filename, struct WSPageProp *PageProp) {
  if (!Filename || !PageProp) return false;

  req_id_t *id = (req_id_t *)calloc(1, sizeof(req_id_t));
  if (!id) return false;

  size_t n = strlen(Filename);
  id->uri = (char *)calloc(n + 1, 1);
  if (!id->uri) {
    free(id);
    return false;
  }
  memcpy(id->uri, Filename, n);
  id->uri[n] = '\0';

  PageProp->FileID = (uintptr_t)id;
  PageProp->DynamicFile = true;
  PageProp->Cookies = NULL;
  PageProp->Gets = NULL;
  PageProp->Posts = NULL;

  return true;
}

void FS_SendFile(struct WebServer *Web, uintptr_t FileID) {
  req_id_t *id = (req_id_t *)FileID;

  dispatch_request(Web, (id && id->uri) ? id->uri : "/");

  free_req_id(id);
}

/* ------------------------------------------------------------------------- */
/* Stop / finalize (idempotent)                                               */
/* ------------------------------------------------------------------------- */

static void stop_ctx(server_ctx_t *ctx) {
  if (!ctx) return;

  if (ctx->running) {
    WS_Shutdown();
    if (ctx->started_socket_system) {
      SocketsCon_ShutdownSocketConSystem();
      ctx->started_socket_system = 0;
    }
    ctx->running = 0;
  }
}

static void server_finalizer(SEXP xptr) {
  server_ctx_t *ctx = (server_ctx_t *)R_ExternalPtrAddr(xptr);
  if (ctx) {
    /* If we're in dispatch, defer actual stop to explicit stop call.
       But finalizers generally run at GC/unload; being defensive. */
    if (!ctx->in_dispatch) {
      stop_ctx(ctx);
      free(ctx);
      R_ClearExternalPtr(xptr);
    }
  }
}

/* ------------------------------------------------------------------------- */
/* .Call entry points                                                         */
/* ------------------------------------------------------------------------- */

SEXP c_start_server(SEXP port, SEXP handlers_env) {
  if (g_server_xptr && g_server_xptr != R_NilValue) {
    Rf_error("Server already started");
  }

  if (TYPEOF(port) != INTSXP || Rf_length(port) != 1) {
    Rf_error("port must be integer(1)");
  }
  int p = INTEGER(port)[0];
  if (p < 1 || p > 65535) {
    Rf_error("port out of range");
  }
  if (TYPEOF(handlers_env) != ENVSXP) {
    Rf_error("handlers_env must be an environment");
  }

  server_ctx_t *ctx = (server_ctx_t *)calloc(1, sizeof(server_ctx_t));
  if (!ctx) Rf_error("Out of memory");

  ctx->port = (uint16_t)p;

  SocketsCon_InitSocketConSystem();
  ctx->started_socket_system = 1;

  WS_Init();
  if (!WS_Start(ctx->port)) {
    SocketsCon_ShutdownSocketConSystem();
    ctx->started_socket_system = 0;
    free(ctx);
    Rf_error("WS_Start failed");
  }

  ctx->running = 1;
  ctx->in_dispatch = 0;
  ctx->stop_requested = 0;

  SEXP tag = PROTECT(Rf_mkString("bittyhttpR_server"));
  SEXP xptr = PROTECT(R_MakeExternalPtr((void *)ctx, tag, handlers_env));
  R_RegisterCFinalizerEx(xptr, server_finalizer, TRUE);

  g_server_xptr = xptr;
  R_PreserveObject(g_server_xptr);

  UNPROTECT(2);
  return xptr;
}

SEXP c_poll_server(SEXP n) {
  server_ctx_t *ctx = get_ctx();
  if (!ctx || !ctx->running) {
    Rf_error("Server not running");
  }

  if (TYPEOF(n) != INTSXP || Rf_length(n) != 1) {
    Rf_error("n must be integer(1)");
  }
  int ticks = INTEGER(n)[0];
  if (ticks < 1) {
    Rf_error("n must be >= 1");
  }

  /* Do not allow poll from inside a handler */
  if (ctx->in_dispatch) {
    Rf_error("poll_server() called from within a handler is not allowed");
  }

  for (int i = 0; i < ticks; i++) {
    WS_Tick();
  }

  /* If a stop was requested, run it now (not currently set in this MVP). */
  if (ctx->stop_requested && !ctx->in_dispatch) {
    stop_ctx(ctx);
  }

  return Rf_ScalarLogical(1);
}

SEXP c_stop_server(void) {
  if (!g_server_xptr || g_server_xptr == R_NilValue) {
    return Rf_ScalarLogical(1);
  }

  server_ctx_t *ctx = (server_ctx_t *)R_ExternalPtrAddr(g_server_xptr);
  if (ctx) {
    if (ctx->in_dispatch) {
      /* Defer stop until after dispatch returns */
      ctx->stop_requested = 1;
      return Rf_ScalarLogical(1);
    }

    stop_ctx(ctx);
    free(ctx);
    R_ClearExternalPtr(g_server_xptr);
  }

  R_ReleaseObject(g_server_xptr);
  g_server_xptr = R_NilValue;

  return Rf_ScalarLogical(1);
}
