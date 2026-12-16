/*************************************************************************
 *
 *  This file is part of the ACT library
 *
 *  Copyright (c) 2018-2019 Rajit Manohar
 *
 *  This program is free software; you can redistribute it and/or
 *  modify it under the terms of the GNU General Public License
 *  as published by the Free Software Foundation; either version 2
 *  of the License, or (at your option) any later version.
 *
 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with this program; if not, write to the Free Software
 *  Foundation, Inc., 51 Franklin Street, Fifth Floor,
 *  Boston, MA  02110-1301, USA.
 *
 **************************************************************************
 */
#include <act/act.h>
#include <act/types.h>
#include <act/lang.h>
#include <act/inst.h>
#include <act/body.h>
#include <act/value.h>
#include <act/inline.h>
#include "prs.h"
#include <common/qops.h>
#include <common/config.h>
#include <string.h>

static int _chp_freshvar_count = 0;
static list_t *in_chp = NULL;

static act_chp_lang_t *chp_expand_1 (act_chp_lang_t *c, ActNamespace *ns, Scope *s, bool hse_mode);
static bool _dynamic_replace (ActId *id, Scope *s, Array **ret_a);
static void chp_check_var (ActId *id, Scope *s);

/*
 * Return a fresh ID of the specified type within the scope
 */
static ActId *_gen_chp_fresh_var (Scope *s, InstType *it)
{
  char buf[1024];
  s->findFresh ("_fv", &_chp_freshvar_count);
  snprintf (buf, 1024, "_fv%d", _chp_freshvar_count);
  s->Add (buf, it);
  ActNamespace::Act()->addGeneratedVar (s, s->LookupVal (buf));
  return new ActId (string_cache (buf));
}

/*
 * Any structture references have to be changed to assignments
 * followed by replacement with the ID.
 */
static void _chp_expr_unstruct (list_t *l, Scope *s, Expr *e)
{
  if (!e) return;
  
  switch (e->type) {
  case E_STRUCT_REF:
    {
      InstType *it = act_expr_insttype (s, e->u.e.l, NULL, 2);
      act_chp_lang_t *c;
      Assert (it, "What?");
      it->MkCached ();
      s->findFresh ("_us", &_chp_freshvar_count);
      char buf[1024];
      snprintf (buf, 1024, "_us%d", _chp_freshvar_count);
      s->Add (buf, it);
      ActNamespace::Act()->addGeneratedVar (s, s->LookupVal (buf));
      NEW (c, act_chp_lang_t);
      c->space = NULL;
      c->label = NULL;
      c->type = ACT_CHP_ASSIGN;
      c->u.assign.id = new ActId (string_cache (buf));
      c->u.assign.e = e->u.e.l;
      list_append (l, c);
      e->type = E_VAR;
      ActId *x = new ActId (string_cache (buf));
      Assert (e->u.e.r->type == E_VAR, "What?");
      x->Append ((ActId *)e->u.e.r->u.e.l);
      e->u.e.l = (Expr *) x;
      e->u.e.r = NULL;
    }
    break;
    
  case E_VAR:
  case E_PROBE:
    break;

  case E_ANDLOOP:
  case E_ORLOOP:
  case E_PLUSLOOP:
  case E_MULTLOOP:
  case E_XORLOOP:
    /* should not be here */
    break;

  case E_AND:
  case E_OR:
  case E_XOR:
  case E_PLUS:
  case E_MINUS:
  case E_MULT:
  case E_DIV:
  case E_MOD:
  case E_LSL:
  case E_LSR:
  case E_ASR:
  case E_LT:
  case E_GT:
  case E_LE:
  case E_GE:
  case E_EQ:
  case E_NE:
    _chp_expr_unstruct (l, s, e->u.e.l);
    _chp_expr_unstruct (l, s, e->u.e.r);
    break;

  case E_NOT:
  case E_COMPLEMENT:
  case E_UMINUS:
  case E_BITFIELD:
    _chp_expr_unstruct (l, s, e->u.e.l);
    break;

  case E_QUERY: 
    _chp_expr_unstruct (l, s, e->u.e.l);
    _chp_expr_unstruct (l, s, e->u.e.r->u.e.l);
    _chp_expr_unstruct (l, s, e->u.e.r->u.e.r);
    break;

  case E_COLON:
    break;

  case E_BUILTIN_INT:
  case E_BUILTIN_BOOL:
    _chp_expr_unstruct (l, s, e->u.e.l);
    break;

  case E_FUNCTION:
    e = e->u.fn.r;
    while (e) {
      _chp_expr_unstruct (l, s, e->u.e.l);
      e = e->u.e.r;
    }
    break;

  case E_CONCAT:
    while (e) {
      _chp_expr_unstruct (l, s, e->u.e.l);
      e = e->u.e.r;
    }
    break;

  case E_INT:
  case E_REAL:
  case E_TRUE:
  case E_FALSE:
    break;

  case E_ARRAY:
  case E_SUBRANGE:
  case E_SELF:
  case E_SELF_ACK:
    break;

  default:
    fatal_error ("Unknown type %d in unstruct function", e->type);
    break;
  }
  return;
}

static list_t *chp_expr_unstruct (Scope *s, Expr *e)
{
  list_t *l = list_new ();
  _chp_expr_unstruct (l, s, e);
  if (list_isempty (l)) {
    list_free (l);
    l = NULL;
  }
  return l;
}

/*--- 
  chp expressions have a slightly different expansion, because
  they might use real arrays
 *---
 */
static Expr *chp_expr_expand (Expr *e, ActNamespace *ns, Scope *s)
{
  if (stack_ipeek (in_chp)) {
    return expr_expand (e, ns, s, ACT_EXPR_EXFLAG_CHPEX);
  }
  else {
    return expr_expand (e, ns, s, ACT_EXPR_EXFLAG_HSEEX);
  }    
}

void act_chp_free (act_chp_lang_t *c)
{
  listitem_t *li;
  act_chp_gc_t *tmpgc, *gc;
  if (!c) {
    return;
  }
  switch (c->type) {
  case ACT_CHP_SEMI:
  case ACT_CHP_COMMA:
    for (li = list_first (c->u.semi_comma.cmd); li; li = list_next (li)) {
      act_chp_free ((act_chp_lang_t *) list_value (li));
    }
    list_free (c->u.semi_comma.cmd);
    break;

  case ACT_HSE_FRAGMENTS:
    act_chp_free (c->u.frag.body);
    act_chp_free (c->u.frag.next);
    if (c->u.frag.exit_conds) {
      for (li = list_first (c->u.frag.exit_conds); li; li = list_next (li)) {
	expr_ex_free ((Expr *)list_value (li));
	li = list_next (li);
      }
      list_free (c->u.frag.exit_conds);
    }
    break;

  case ACT_CHP_SELECT:
  case ACT_CHP_SELECT_NONDET:
  case ACT_CHP_LOOP:
  case ACT_CHP_DOLOOP:
    gc = c->u.gc;
    while (gc) {
      act_chp_free (gc->s);
      expr_ex_free (gc->g);
      tmpgc = gc;
      gc = gc->next;
      FREE (tmpgc);
    }
    break;

  case ACT_CHP_FUNC:
    for (li = list_first (c->u.func.rhs); li; li = list_next (li)) {
      act_func_arguments_t *arg = (act_func_arguments_t *)list_value (li);
      if (!arg->isstring) {
	expr_ex_free (arg->u.e);
      }
      FREE (arg);
    }
    list_free (c->u.func.rhs);
    break;
     
  case ACT_CHP_SKIP:
    break;

  case ACT_CHP_ASSIGN:
    if (c->u.assign.id) {
      delete c->u.assign.id;
    }
    expr_ex_free (c->u.assign.e);
    break;

  case ACT_CHP_SEND:
  case ACT_CHP_RECV:
    if (c->u.comm.chan) {
      delete c->u.comm.chan;
    }
    if (c->u.comm.var) {
      delete c->u.comm.var;
    }
    expr_ex_free (c->u.comm.e);
    break;

  default:
    fatal_error ("CHP type %d: after expansion!\n", c->type);
    break;
  }
  FREE (c);
}

static int _chp_expanding_macro = 0;
static int _chp_still_in_macro = 0;

void chp_expand_macromode (int v)
{
  _chp_expanding_macro = v;
}

int chp_processing_macro (void)
{
  return _chp_expanding_macro ? 1 : (_chp_still_in_macro ? 1 : 0);
}

void act_chp_macro_check (Scope *s, ActId *id)
{
  if (_chp_expanding_macro) {
    if (!s->localLookup (id, NULL)) {
      act_error_ctxt (stderr);
      fprintf (stderr, "\tIdentifier is not accessible from macro: ");
      id->Print (stderr);
      fprintf (stderr, "\n");
      exit (1);
    }
  }
}

/*
 * This is a chp variable to be read. So it can have array
 * dereferences
 */
static ActId *expand_var_read (ActId *id, ActNamespace *ns, Scope *s)
{
  ActId *idtmp;
  Expr *etmp;
  
  if (!id) return NULL;

  /* this needs to be changed  to: expand as much as possible, not
     full expand. It needs to be a non-array variable type.
  */
  idtmp = id->Expand (ns, s);
  
  etmp = idtmp->Eval (ns, s);
  Assert (etmp->type == E_VAR, "Hmm");
  if ((ActId *)etmp->u.e.l != idtmp) {
    delete idtmp;
  }
  idtmp = (ActId *)etmp->u.e.l;
  /* check that type is a bool */
  FREE (etmp);
  return idtmp;

}
/*
 * This is a chp variable to be written. So it can have array
 * dereferences
 */
ActId *expand_var_write (ActId *id, ActNamespace *ns, Scope *s, bool hse_mode)
{
  ActId *idtmp;
  Expr *etmp;
  
  if (!id) return NULL;

  /* this needs to be changed  to: expand as much as possible, not
     full expand. It needs to be a non-array variable type.
  */
  idtmp = id->ExpandCHP (ns, s);

  if (hse_mode) {
    etmp = idtmp->EvalHSE (ns, s, 1);
  }
  else {
    etmp = idtmp->EvalCHP (ns, s, 1);
  }
  Assert (etmp->type == E_VAR, "Hmm");
  if ((ActId *)etmp->u.e.l != idtmp) {
    delete idtmp;
  }
  idtmp = (ActId *)etmp->u.e.l;
  /* check that type is a bool */
  FREE (etmp);
  return idtmp;
}


static ActId *expand_var_chan (ActId *id, ActNamespace *ns, Scope *s)
{
  return expand_var_write (id, ns, s, false);
}


struct single_err {
  act_connection *c;
  int count;
};

class rw_set_error {
 public:
  rw_set_error() {
    A_INIT (errs_);
  }
  ~rw_set_error() {
    A_FREE (errs_);
  }

  void addErr (act_connection *c) {
    for (int i=0; i < A_LEN (errs_); i++) {
      if (errs_[i].c == c) {
	errs_[i].count++;
	return;
      }
    }
    A_NEW (errs_, struct single_err);
    A_NEXT (errs_).c = c;
    A_NEXT (errs_).count = 1;
    A_INC (errs_);
  }

  bool isErr() {
    return A_LEN (errs_) != 0 ? true : false;
  }

  void printErrs() {
    warning ("potential write conflict in CHP description");
    for (int i=0; i < A_LEN (errs_); i++) {
      ActId *idtmp = errs_[i].c->toid();
      fprintf (stderr, "   Variable: `");
      idtmp->Print (stderr);
      fprintf (stderr, "'");
      if (errs_[i].count > 1) {
	fprintf (stderr, " (count=%d)", errs_[i].count);
      }
      fprintf (stderr, "\n");
      delete idtmp;
    }
  }

 private:
  A_DECL (struct single_err, errs_);
};

class rw_sets {
 public:
  rw_sets() {
    A_INIT (reads);
    A_INIT (writes);
  }

  ~rw_sets() {
    A_FREE (reads);
    A_FREE (writes);
  }

  void addRead (act_connection *c) {
    for (int i=0; i < A_LEN (reads); i++) {
      if (reads[i] == c)
	return;
    }
    A_NEW (reads, act_connection *);
    A_NEXT (reads) = c;
    A_INC (reads);
  }

  bool isWrite (act_connection *c) {
    for (int i=0; i < A_LEN (writes); i++) {
      if (writes[i] == c) {
	return true;
      }
    }
    return false;
  }

  void addWrite (act_connection *c) {
    if (isWrite (c)) {
      return;
    }
    A_NEW (writes, act_connection *);
    A_NEXT (writes) = c;
    A_INC (writes);
  }

  act_connection *isConflict (rw_sets &r) {
    for (int i=0; i < A_LEN (reads); i++) {
      if (r.isWrite (reads[i])) {
	return reads[i];
      }
    }
    for (int i=0; i < A_LEN (writes); i++) {
      if (r.isWrite (writes[i])) {
	return writes[i];
      }
    }
    return nullptr;
  }

private:

  A_DECL (act_connection *, reads);
  A_DECL (act_connection *, writes);
};


static void _add_dynamic_var (struct Hashtable **H, ActId *id)
{
  if (!id) return;
  if (id->isDynamicDeref ()) {
    if (!*H) {
      *H = hash_new (4);
    }
    if (!hash_lookup (*H, id->getName())) {
      hash_add (*H, id->getName());
    }
  }
}

static void _compute_dynamic_vars (struct Hashtable **H, Expr *e)
{
  if (!e) {
    return;
  }

  switch (e->type) {

  case E_ANDLOOP:
  case E_ORLOOP:
  case E_PLUSLOOP:
  case E_MULTLOOP:
  case E_XORLOOP:
    /* should not be here */
    break;

  case E_AND:
  case E_OR:
  case E_XOR:
  case E_PLUS:
  case E_MINUS:
  case E_MULT:
  case E_DIV:
  case E_MOD:
  case E_LSL:
  case E_LSR:
  case E_ASR:
  case E_LT:
  case E_GT:
  case E_LE:
  case E_GE:
  case E_EQ:
  case E_NE:
    _compute_dynamic_vars (H, e->u.e.l);
    _compute_dynamic_vars (H, e->u.e.r);
    break;

  case E_NOT:
  case E_COMPLEMENT:
  case E_UMINUS:
  case E_BITFIELD:
    _compute_dynamic_vars (H, e->u.e.l);
    break;

  case E_QUERY:
    _compute_dynamic_vars (H, e->u.e.l);
    _compute_dynamic_vars (H, e->u.e.r->u.e.l);
    _compute_dynamic_vars (H, e->u.e.r->u.e.r);
    break;

  case E_COLON:
    break;

  case E_PROBE:
    _add_dynamic_var (H, (ActId *)e->u.e.l);
    break;

  case E_BUILTIN_INT:
  case E_BUILTIN_BOOL:
    _compute_dynamic_vars (H, e->u.e.l);
    break;

  case E_FUNCTION:
    e = e->u.fn.r;
    while (e) {
      _compute_dynamic_vars (H, e->u.e.l);
      e = e->u.e.r;
    }
    break;

  case E_CONCAT:
    while (e) {
      _compute_dynamic_vars (H, e->u.e.l);
      e = e->u.e.r;
    }
    break;

  case E_VAR:
    _add_dynamic_var (H, (ActId *)e->u.e.l);
    break;

  case E_INT:
  case E_REAL:
  case E_TRUE:
  case E_FALSE:
    break;

  case E_ARRAY:
  case E_SUBRANGE:
  case E_SELF:
  case E_SELF_ACK:
    break;

  default:
    fatal_error ("Unknown expression type (%d)!", e->type);
    break;
  }
}

static void _compute_dynamic_vars (struct Hashtable **H,
				   act_chp_lang_t *c)
{
  listitem_t *li;
  act_chp_gc_t *gc;

  if (!c) return;
  switch (c->type) {
  case ACT_CHP_SEMI:
  case ACT_CHP_COMMA:
    for (li = list_first (c->u.semi_comma.cmd); li; li = list_next (li)) {
      _compute_dynamic_vars (H, (act_chp_lang_t *) list_value (li));
    }
    break;

  case ACT_HSE_FRAGMENTS:
    break;

  case ACT_CHP_SELECT:
  case ACT_CHP_SELECT_NONDET:
  case ACT_CHP_LOOP:
  case ACT_CHP_DOLOOP:
    for (gc = c->u.gc; gc; gc = gc->next) {
      _compute_dynamic_vars (H, gc->g);
      _compute_dynamic_vars (H, gc->s);
    }
    break;

  case ACT_CHP_FUNC:
  case ACT_CHP_SKIP:
    break;

  case ACT_CHP_ASSIGN:
    _compute_dynamic_vars (H, c->u.assign.e);
    _add_dynamic_var (H, c->u.assign.id);
    break;

  case ACT_CHP_SEND:
  case ACT_CHP_RECV:
    _add_dynamic_var (H, c->u.comm.chan);
    _add_dynamic_var (H, c->u.comm.var);
    _compute_dynamic_vars (H, c->u.comm.e);
    break;

  default:
    fatal_error ("CHP type %d: after expansion!\n", c->type);
    break;
  }
}

static struct Hashtable *_localdynamic = NULL;

static void _add_var (rw_sets &rw, ActId *id, ActNamespace *ns, Scope *s,
		      int iswrite)
{
  act_connection *c;
  if (!id) return;
  if (_localdynamic && hash_lookup (_localdynamic, id->getName())) {
    ActId *tmp = new ActId (id->getName());
    c = tmp->Canonical (s);
    delete tmp;
  }
  else {
    c = id->Canonical (s);
  }
  if (iswrite) {
    rw.addWrite (c);
  }
  else {
    rw.addRead (c);
  }
}

static void _compute_rw_sets (rw_sets &rw,
			      Expr *e,
			      ActNamespace *ns,
			      Scope *s)
{
  if (!e) {
    return;
  }

  switch (e->type) {

  case E_ANDLOOP:
  case E_ORLOOP:
    break;

  case E_AND:
  case E_OR:
  case E_XOR:
  case E_PLUS:
  case E_MINUS:
  case E_MULT:
  case E_DIV:
  case E_MOD:
  case E_LSL:
  case E_LSR:
  case E_ASR:
  case E_LT:
  case E_GT:
  case E_LE:
  case E_GE:
  case E_EQ:
  case E_NE:
    _compute_rw_sets (rw, e->u.e.l, ns, s);
    _compute_rw_sets (rw, e->u.e.r, ns, s);
    break;

  case E_NOT:
  case E_COMPLEMENT:
  case E_UMINUS:
  case E_BITFIELD:
    _compute_rw_sets (rw, e->u.e.l, ns, s);
    break;

  case E_QUERY:
    _compute_rw_sets (rw, e->u.e.l, ns, s);
    _compute_rw_sets (rw, e->u.e.r->u.e.l, ns, s);
    _compute_rw_sets (rw, e->u.e.r->u.e.r, ns, s);
    break;

  case E_COLON:
    break;

  case E_PROBE:
    _add_var (rw, (ActId *)e->u.e.l, ns, s, 0);
    break;

  case E_BUILTIN_INT:
  case E_BUILTIN_BOOL:
    _compute_rw_sets (rw, e->u.e.l, ns, s);
    break;

  case E_FUNCTION:
    e = e->u.fn.r;
    while (e) {
      _compute_rw_sets (rw, e->u.e.l, ns, s);
      e = e->u.e.r;
    }
    break;

  case E_CONCAT:
    while (e) {
      _compute_rw_sets (rw, e->u.e.l, ns, s);
      e = e->u.e.r;
    }
    break;

  case E_VAR:
    _add_var (rw, (ActId *)e->u.e.l, ns, s, 0);
    break;

  case E_INT:
  case E_REAL:
  case E_TRUE:
  case E_FALSE:
    break;

  case E_ARRAY:
  case E_SUBRANGE:
  case E_SELF:
  case E_SELF_ACK:
    break;

  default:
    fatal_error ("Unknown expression type (%d)!", e->type);
    break;
  }
}

static void _compute_rw_sets (rw_sets &rw,
			      act_chp_lang_t *c,
			      ActNamespace *ns,
			      Scope *s)
{
  listitem_t *li;
  act_chp_gc_t *gc;

  if (!c) return;
  switch (c->type) {
  case ACT_CHP_SEMI:
  case ACT_CHP_COMMA:
    for (li = list_first (c->u.semi_comma.cmd); li; li = list_next (li)) {
      _compute_rw_sets (rw, (act_chp_lang_t *) list_value (li), ns, s);
    }
    break;

  case ACT_HSE_FRAGMENTS:
    break;

  case ACT_CHP_SELECT:
  case ACT_CHP_SELECT_NONDET:
  case ACT_CHP_LOOP:
  case ACT_CHP_DOLOOP:
    for (gc = c->u.gc; gc; gc = gc->next) {
      _compute_rw_sets (rw, gc->g, ns, s);
      _compute_rw_sets (rw, gc->s, ns, s);
    }
    break;

  case ACT_CHP_FUNC:
  case ACT_CHP_SKIP:
    break;

  case ACT_CHP_ASSIGN:
    _compute_rw_sets (rw, c->u.assign.e, ns, s);
    _add_var (rw, c->u.assign.id, ns, s, 1);
    break;

  case ACT_CHP_SEND:
  case ACT_CHP_RECV:
    _add_var (rw, c->u.comm.chan, ns, s, 1);
    _add_var (rw, c->u.comm.var, ns, s, 1);
    _compute_rw_sets (rw, c->u.comm.e, ns, s);
    break;

  default:
    fatal_error ("CHP type %d: after expansion!\n", c->type);
    break;
  }
}


static void _check_concurrent_conflicts (act_chp_lang_t *c,
					 ActNamespace *ns,
					 Scope *s)
{
  listitem_t *li;
  act_chp_gc_t *gc;

  if (!c) return;
  switch (c->type) {
  case ACT_CHP_SEMI:
    for (li = list_first (c->u.semi_comma.cmd); li; li = list_next (li)) {
      _check_concurrent_conflicts ((act_chp_lang_t *) list_value (li), ns, s);
    }
    break;

  case ACT_CHP_COMMA:
    {
      int count = 0;
      for (li = list_first (c->u.semi_comma.cmd); li; li = list_next (li)) {
	count++;
      }
      if (count < 2) {
	return;
      }
      rw_sets *rw = new rw_sets[count];
      rw_set_error errs;
      count = 0;
      for (li = list_first (c->u.semi_comma.cmd); li; li = list_next (li)) {
	_compute_rw_sets (rw[count], (act_chp_lang_t *)list_value (li), ns, s);
	count++;
      }
      for (int i=0; i < count; i++) {
	for (int j = i+1; j < count; j++) {
	  act_connection *tmp;
	  tmp = rw[i].isConflict (rw[j]);
	  if (tmp) {
	    errs.addErr (tmp);
	  }
	  tmp = rw[j].isConflict (rw[i]);
	  if (tmp) {
	    errs.addErr (tmp);
	  }
	}
      }
      if (errs.isErr()) {
	act_error_ctxt (stderr);
	errs.printErrs();
      }
      delete [] rw;
    }
    break;

  case ACT_HSE_FRAGMENTS:
    break;

  case ACT_CHP_SELECT:
  case ACT_CHP_SELECT_NONDET:
  case ACT_CHP_LOOP:
  case ACT_CHP_DOLOOP:
    for (gc = c->u.gc; gc; gc = gc->next) {
      _check_concurrent_conflicts (gc->s, ns, s);
    }
    break;

  case ACT_CHP_SKIP:
  case ACT_CHP_ASSIGN:
  case ACT_CHP_SEND:
  case ACT_CHP_RECV:
  case ACT_CHP_FUNC:
    break;

  default:
    fatal_error ("CHP type %d: after expansion!\n", c->type);
    break;
  }
}

static act_chp *chp_or_hse_expand (act_chp *c, ActNamespace *ns, Scope *s,
				   bool is_chp)
{
  act_chp *ret;
  if (!c) return NULL;

  NEW (ret, act_chp);

  _chp_freshvar_count = 0;
  
  ret->vdd = expand_var_read (c->vdd, ns, s);
  ret->gnd = expand_var_read (c->gnd, ns, s);
  ret->psc = expand_var_read (c->psc, ns, s);
  ret->nsc = expand_var_read (c->nsc, ns, s);
  _act_chp_is_synth_flag = 1;

  if (is_chp) {
    ret->c = chp_expand (c->c, ns, s);
  }
  else {
    ret->c = hse_expand (c->c, ns, s);
  }
  ret->is_synthesizable = _act_chp_is_synth_flag;

  struct Hashtable *H = NULL;
  _compute_dynamic_vars (&H, ret->c);
  _localdynamic = H;

  if (ret->c && ret->c->type == ACT_CHP_COMMA) {
    listitem_t *li;
    for (li = list_first (ret->c->u.semi_comma.cmd); li; li = list_next (li)) {
      _check_concurrent_conflicts ((act_chp_lang_t *) list_value (li), ns, s);
    }
  }
  else {
    _check_concurrent_conflicts (ret->c, ns, s);
  }
  if (_localdynamic) {
    hash_free (_localdynamic);
    _localdynamic = NULL;
  }

  return ret;
}


act_chp *chp_expand (act_chp *c, ActNamespace *ns, Scope *s)
{
  return chp_or_hse_expand (c, ns, s, true);
}

static int _has_probe (Expr *e)
{
  if (!e) return 0;
  switch (e->type) {
  case E_AND:
  case E_OR:
  case E_XOR:
  case E_LT:
  case E_GT:
  case E_LE:
  case E_GE:
  case E_EQ:
  case E_NE:
  case E_PLUS:
  case E_MINUS:
  case E_MULT:
  case E_DIV: 
  case E_MOD:
  case E_LSL:
  case E_LSR:
  case E_ASR:
    return _has_probe (e->u.e.l) || _has_probe (e->u.e.r);
    break;
    
  case E_NOT:
  case E_COMPLEMENT:
  case E_UMINUS:
  case E_BITFIELD:
    return _has_probe (e->u.e.l);
    break;

  case E_QUERY:
    return _has_probe (e->u.e.l) ||
      _has_probe (e->u.e.r->u.e.l) ||
      _has_probe (e->u.e.r->u.e.r);
    break;
    
  case E_FUNCTION:
    {
      Expr *tmp = e->u.fn.r;
      Assert (!tmp || tmp->type == E_LT, "Function elaboration?");
      while (tmp) {
	if (_has_probe (tmp->u.e.l)) {
	  return 1;
	}
	tmp = tmp->u.e.r;
      }
    }
    return 0;
    break;

  case E_PROBE:
    return 1;
    break;

  case E_VAR:
  case E_TRUE:
  case E_FALSE:
  case E_INT:
    return 0;
    break;

  case E_CONCAT:
    while (e) {
      if (_has_probe (e->u.e.l)) {
	return 1;
      }
      e = e->u.e.r;
    }
    return 0;

  case E_BUILTIN_BOOL:
  case E_BUILTIN_INT:
    return _has_probe (e->u.e.l);
    break;

  default:
    fatal_error ("Unknown/unexpected type (%d)\n", e->type);
    return 1;
    break;
  }
}
    

static Expr *_chp_fix_nnf (Expr *e, int invert)
{
  Expr *t;

  if (!e) return e;
  
  switch (e->type) {
  case E_AND:
  case E_OR:
    e->u.e.l = _chp_fix_nnf (e->u.e.l, invert);
    e->u.e.r = _chp_fix_nnf (e->u.e.r, invert);
    if (invert) {
      if (e->type == E_AND) {
	e->type = E_OR;
      }
      else {
	e->type = E_AND;
      }
    }
    break;

  case E_NOT:
    t = _chp_fix_nnf (e->u.e.l, 1-invert);
    FREE (e);
    e = t;
    break;

  case E_XOR:
    e->u.e.l = _chp_fix_nnf (e->u.e.l, invert);
    e->u.e.r = _chp_fix_nnf (e->u.e.r, 0);
    break;

  case E_LT:
    e->u.e.l = _chp_fix_nnf (e->u.e.l, 0);
    e->u.e.r = _chp_fix_nnf (e->u.e.r, 0);
    if (invert) e->type = E_GE;
    break;
    
  case E_GT:
    e->u.e.l = _chp_fix_nnf (e->u.e.l, 0);
    e->u.e.r = _chp_fix_nnf (e->u.e.r, 0);
    if (invert) e->type = E_LE;
    break;
    
  case E_LE:
    e->u.e.l = _chp_fix_nnf (e->u.e.l, 0);
    e->u.e.r = _chp_fix_nnf (e->u.e.r, 0);
    if (invert) e->type = E_GT;
    break;
    
  case E_GE:
    e->u.e.l = _chp_fix_nnf (e->u.e.l, 0);
    e->u.e.r = _chp_fix_nnf (e->u.e.r, 0);
    if (invert) e->type = E_LT;
    break;

  case E_EQ:
    e->u.e.l = _chp_fix_nnf (e->u.e.l, 0);
    e->u.e.r = _chp_fix_nnf (e->u.e.r, 0);
    if (invert) e->type = E_NE;
    break;
    
  case E_NE:
    e->u.e.l = _chp_fix_nnf (e->u.e.l, 0);
    e->u.e.r = _chp_fix_nnf (e->u.e.r, 0);
    if (invert) e->type = E_EQ;
    break;
    
    
  case E_COMPLEMENT:
  case E_UMINUS:
    Assert (invert == 0, "What?");
    e->u.e.l = _chp_fix_nnf (e->u.e.l, invert);
    break;

  case E_QUERY:
    e->u.e.l = _chp_fix_nnf (e->u.e.l, 0);
    e->u.e.r->u.e.l = _chp_fix_nnf (e->u.e.r->u.e.l, invert);
    e->u.e.r->u.e.r = _chp_fix_nnf (e->u.e.r->u.e.r, invert);
    break;
    

  case E_PLUS:
  case E_MINUS:
  case E_MULT:
  case E_DIV: 
  case E_MOD:
  case E_LSL:
  case E_LSR:
  case E_ASR:
    if (invert) {
      fatal_error ("Unexpected type %d with inversion?", e->type);
    }
    e->u.e.l = _chp_fix_nnf (e->u.e.l, 0);
    e->u.e.r = _chp_fix_nnf (e->u.e.r, 0);
    break;
    
  case E_FUNCTION:
    if (invert) {
      NEW (t, Expr);
      t->type = E_NOT;
      t->u.e.l = e;
      t->u.e.r = NULL;
    }
    {
      Expr *tmp = e->u.fn.r;
      Assert (!tmp || tmp->type == E_LT, "Function elaboration?");
      while (tmp) {
	if (_has_probe (tmp->u.e.l)) {
	  warning ("Probes in function arguments not correctly supported");
	}
	tmp = tmp->u.e.r;
      }
    }
    if (invert) {
      e = t;
    }
    break;

  case E_STRUCT_REF:
    if (invert) {
      NEW (t, Expr);
      t->type = E_NOT;
      t->u.e.l = e;
      t->u.e.r = NULL;
    }
    if (_has_probe (e->u.e.l)) {
      warning ("Probes in structure references not correctly supported");
    }
    if (invert) {
      e = t;
    }
    break;

  case E_PROBE:
    if (invert) {
      NEW (t, Expr);
      t->type = E_NOT;
      t->u.e.l = e;
      t->u.e.r = NULL;
      e = t;
    }
    break;

  case E_VAR:
    if (invert) {
      NEW (t, Expr);
      t->type = E_NOT;
      t->u.e.l = e;
      t->u.e.r = NULL;
      e = t;
    }
    break;

  case E_BUILTIN_BOOL:
    if (invert) {
      NEW (t, Expr);
      t->type = E_NOT;
      t->u.e.l = e;
      t->u.e.r = NULL;
      e->u.e.l = _chp_fix_nnf (e->u.e.l, 0);
      e = t;
    }
    else {
      e->u.e.l = _chp_fix_nnf (e->u.e.l, 0);
    }
    break;

  case E_TRUE:
    if (invert) {
      Expr tmp;
      tmp.type = E_FALSE;
      tmp.u.e.l = NULL;
      tmp.u.e.r = NULL;
      e = TypeFactory::NewExpr (&tmp);
    }
    break;
    
  case E_FALSE:
    if (invert) {
      Expr tmp;
      tmp.type = E_TRUE;
      tmp.u.e.l = NULL;
      tmp.u.e.r = NULL;
      e = TypeFactory::NewExpr (&tmp);
    }
    break;

  case E_CONCAT:
    if (invert) {
      fatal_error ("Unexpected type %d with inversion?", e->type);
    }
    break;

  case E_BUILTIN_INT:
  case E_BITFIELD:
  case E_INT:
    if (invert) {
      fatal_error ("Unknown/unexpected type (%d)\n", e->type);
    }
    break;
    
  default:
    fatal_error ("Unknown/unexpected type (%d)\n", e->type);
    break;
  }
  return e;
}

static pHashtable *pmap = NULL;
static int _expr_has_probes = 0;
static int _expr_has_nonlocal_vars = 0;

static Expr *_process_probes (Expr *e)
{
  phash_iter_t iter;
  phash_bucket_t *b;
  
  if (pmap->n > 0) {
    _expr_has_probes = 1;
    phash_iter_init (pmap, &iter);
    while ((b = phash_iter_next (pmap, &iter))) {
      if (b->i == 0) {
	Expr *t;
	act_connection *c = (act_connection *)b->key;
	NEW (t, Expr);
	t->type = E_AND;
	t->u.e.r = e;
	e = t;
	NEW (t->u.e.l, Expr);
	t = t->u.e.l;
	t->type = E_PROBE;
	t->u.e.l = (Expr *)c->toid();
	t->u.e.r = NULL;
      }
    }
    phash_clear (pmap);
  }
  return e;
}


static Expr *_chp_add_probes (Expr *e, ActNamespace *ns, Scope *s, int isbool)
{
  phash_bucket_t *b;
  act_connection *c;

  if (!e) return e;
  
  switch (e->type) {
  case E_AND:
    e->u.e.l = _chp_add_probes (e->u.e.l, ns, s, isbool);
    e->u.e.r = _chp_add_probes (e->u.e.r, ns, s, isbool);
    if (isbool) {
      e = _process_probes (e);
    }
    break;

  case E_OR:
    e->u.e.l = _chp_add_probes (e->u.e.l, ns, s, isbool);
    if (isbool) {
      e->u.e.l = _process_probes (e->u.e.l);
    }
    e->u.e.r = _chp_add_probes (e->u.e.r, ns, s, isbool);
    if (isbool) {
      e->u.e.r = _process_probes (e->u.e.r);
    }
    break;

  case E_NOT:
    e->u.e.l = _chp_add_probes (e->u.e.l, ns, s, isbool);
    if (isbool) {
      e = _process_probes (e);
    }
    break;

  case E_XOR:
    e->u.e.l = _chp_add_probes (e->u.e.l, ns, s, isbool);
    e->u.e.r = _chp_add_probes (e->u.e.r, ns, s, isbool);
    if (isbool) {
      e = _process_probes (e);
    }
    break;
    
  case E_LT:
  case E_GT:
  case E_LE:
  case E_GE:
  case E_EQ:
  case E_NE:
    e->u.e.l = _chp_add_probes (e->u.e.l, ns, s, 0);
    e->u.e.r = _chp_add_probes (e->u.e.r, ns, s, 0);
    e = _process_probes (e);
    break;

  case E_COMPLEMENT:
  case E_UMINUS:
  case E_BITFIELD:
    e->u.e.l = _chp_add_probes (e->u.e.l, ns, s, 0);
    break;

  case E_QUERY:
    e->u.e.l = _chp_add_probes (e->u.e.l, ns, s, 1);
    e->u.e.r->u.e.l = _chp_add_probes (e->u.e.r->u.e.l, ns, s, isbool);
    e->u.e.r->u.e.r = _chp_add_probes (e->u.e.r->u.e.r, ns, s, isbool);
    break;

  case E_PROBE:
    c = ((ActId *)e->u.e.l)->Canonical (s);
    b = phash_lookup (pmap, c);
    if (!b) {
      b = phash_add (pmap, c);
      b->i = 1;
    }
    break;
    
  case E_PLUS:
  case E_MINUS:
  case E_MULT:
  case E_DIV: 
  case E_MOD:
  case E_LSL:
  case E_LSR:
  case E_ASR:
    e->u.e.l = _chp_add_probes (e->u.e.l, ns, s, 0);
    e->u.e.r = _chp_add_probes (e->u.e.r, ns, s, 0);
    break;
    
  case E_FUNCTION:
  case E_STRUCT_REF:
    /*-- nothing to do --*/
    break;

  case E_VAR:
    /*--  check if this is an channel! --*/
    act_chp_macro_check (s, (ActId *)e->u.e.l);
    {
      InstType *it =  s->FullLookup ((ActId *)e->u.e.l, NULL);
      if (TypeFactory::isChanType (it)) {
	c = ((ActId *)e->u.e.l)->Canonical (s);
	b = phash_lookup (pmap, c);
	if (b) {
	  /*-- ok has been recorded already --*/
	}
	else {
	  b = phash_add (pmap, c);
	  b->i = 0;		/* 0 = used as a variable */
	}
      }
      else {
	if (((ActId *)e->u.e.l)->isNonLocal (s)) {
	  _expr_has_nonlocal_vars = 1;
	}
      }
    }
    break;


  case E_BUILTIN_BOOL:
  case E_BUILTIN_INT:
    e->u.e.l = _chp_add_probes (e->u.e.l, ns, s, 0);
    break;

  case E_CONCAT:
    {
      Expr *tmp = e;
      while (tmp) {
	tmp->u.e.l = _chp_add_probes (tmp->u.e.l, ns, s, 0);
	tmp = tmp->u.e.r;
      }
    }
    break;
    
  case E_TRUE:
  case E_FALSE:
  case E_INT:
    break;
    
  default:
    fatal_error ("Unknown/unexpected type (%d)\n", e->type);
    break;
  }
  return e;
}

static int _expr_has_any_probes (Expr *e)
{
  if (!e) return 0;
  
  switch (e->type) {
  case E_AND:
  case E_XOR:
  case E_OR:
  case E_LT:
  case E_GT:
  case E_LE:
  case E_GE:
  case E_EQ:
  case E_NE:
  case E_PLUS:
  case E_MINUS:
  case E_MULT:
  case E_DIV: 
  case E_MOD:
  case E_LSL:
  case E_LSR:
  case E_ASR:
    if (_expr_has_any_probes (e->u.e.l)) return 1;
    if (_expr_has_any_probes (e->u.e.r)) return 1;
    break;

  case E_NOT:
  case E_COMPLEMENT:
  case E_UMINUS:
  case E_BITFIELD:
    if (_expr_has_any_probes (e->u.e.l)) return 1;
    break;

  case E_QUERY:
    if (_expr_has_any_probes (e->u.e.l)) return 1;
    if (_expr_has_any_probes (e->u.e.r->u.e.l)) return 1;
    if (_expr_has_any_probes (e->u.e.r->u.e.r)) return 1;
    break;

  case E_PROBE:
    return 1;
    break;
    
  case E_VAR:
    return 0;
    break;


  case E_BUILTIN_BOOL:
  case E_BUILTIN_INT:
    if (_expr_has_any_probes (e->u.e.l)) return 1;
    break;

  case E_CONCAT:
    {
      Expr *tmp = e;
      while (tmp) {
	if (_expr_has_any_probes (tmp->u.e.l)) return 1;
	tmp = tmp->u.e.r;
      }
    }
    break;
    
  case E_TRUE:
  case E_FALSE:
  case E_INT:
    return 0;
    break;
    
  default:
    fatal_error ("Unknown/unexpected type (%d)\n", e->type);
    break;
  }
  return 0;
}

int act_expr_has_neg_probes (Expr *e)
{
  if (!e) return 0;
  
  switch (e->type) {
  case E_AND:
  case E_XOR:
  case E_OR:
  case E_LT:
  case E_GT:
  case E_LE:
  case E_GE:
  case E_EQ:
  case E_NE:
  case E_PLUS:
  case E_MINUS:
  case E_MULT:
  case E_DIV: 
  case E_MOD:
  case E_LSL:
  case E_LSR:
  case E_ASR:
    if (act_expr_has_neg_probes (e->u.e.l)) return 1;
    if (act_expr_has_neg_probes (e->u.e.r)) return 1;
    break;

  case E_NOT:
    if (e->u.e.l->type == E_PROBE) {
      return 1;
    }
    break;
    
  case E_COMPLEMENT:
  case E_UMINUS:
  case E_BITFIELD:
    if (act_expr_has_neg_probes (e->u.e.l)) return 1;
    break;

  case E_QUERY:
    if (act_expr_has_neg_probes (e->u.e.l)) return 1;
    if (act_expr_has_neg_probes (e->u.e.r->u.e.l)) return 1;
    if (act_expr_has_neg_probes (e->u.e.r->u.e.r)) return 1;
    break;

  case E_PROBE:
    return 0;
    break;
    
  case E_VAR:
    return 0;
    break;


  case E_BUILTIN_BOOL:
  case E_BUILTIN_INT:
    if (act_expr_has_neg_probes (e->u.e.l)) return 1;
    break;

  case E_CONCAT:
    {
      Expr *tmp = e;
      while (tmp) {
	if (act_expr_has_neg_probes (tmp->u.e.l)) return 1;
	tmp = tmp->u.e.r;
      }
    }
    break;
    
  case E_TRUE:
  case E_FALSE:
  case E_INT:
    return 0;
    break;
    
  default:
    fatal_error ("Unknown/unexpected type (%d)\n", e->type);
    break;
  }
  return 0;
}

static Expr *_prepend_probes (list_t *l, Expr *e)
{
  Expr *ret, *cur, *pexpr, *prev;
  if (list_isempty (l)) {
    return e;
  }
  ret = NULL;
  prev = NULL;
  while (!list_isempty (l)) {
    pexpr = (Expr *)list_delete_head (l);
    if (!ret) {
      NEW (ret, Expr);
      cur = ret;
    }
    else {
      NEW (cur->u.e.r, Expr);
      prev = cur;
      cur = cur->u.e.r;
    }
    cur->type = E_AND;
    cur->u.e.l = pexpr;
    cur->u.e.r = NULL;
  }
  if (e) {
    cur->u.e.r = e;
  }
  else {
    if (prev) {
      prev->u.e.r = cur->u.e.l;
    }
    else {
      ret = cur->u.e.l;
    }
    FREE (cur);
  }
  return ret;
}

/* 
   input is an NNF expression
*/
static Expr *_chp_group_probes (list_t *pl, Expr *e)
{
  Expr *l, *r;
  if (!e) return e;

  switch (e->type) {
  case E_AND:
    l = _chp_group_probes (pl, e->u.e.l);
    r = _chp_group_probes (pl, e->u.e.r);
    if (l && r) {
      e->u.e.l = l;
      e->u.e.r = r;
    }
    else if (l) {
      FREE (e);
      e = l;
    }
    else if (r) {
      FREE (e);
      e = r;
    }
    else {
      FREE (e);
      e = NULL;
    }
    break;

  case E_OR:
    if (!list_isempty (pl)) {
      if (_expr_has_any_probes (e->u.e.l) || _expr_has_any_probes (e->u.e.r)) {
	warning ("Illegal probe usage: all probes must be included in the top-level clause");
      }
      return e;
    }
    l  = _chp_group_probes (pl, e->u.e.l);
    if (!list_isempty (pl)) {
      l = _prepend_probes (pl, l);
    }
    Assert (list_isempty (pl), "Hmm");

    r = _chp_group_probes (pl, e->u.e.r);
    if (!list_isempty (pl)) {
      r = _prepend_probes (pl, r);
    }
    Assert (list_isempty (pl), "What?");

    e->u.e.l = l;
    e->u.e.r = r;
    break;

  case E_PROBE:
    list_append (pl, e);
    e = NULL;
    break;

  case E_NOT:
    break;

  default:
    if (_expr_has_any_probes (e)) {
      warning ("Illegal probe usage: all probes must be in the top-level clause");
    }
    break;
  }
  return e;
}

static void chp_update_dynarray_expr (Expr *e, Scope *s);

static Expr *_chp_fix_guardexpr (Expr *e, ActNamespace *ns, Scope *s)
{
  e = _chp_fix_nnf (e, 0);
  chp_update_dynarray_expr (e, s);

  _expr_has_nonlocal_vars = 0;
  pmap = phash_new (4);
  e = _chp_add_probes (e, ns, s, 1);
  if (pmap->n > 0) {
    _expr_has_probes = 1;
    _expr_has_nonlocal_vars = 1;
  }
  phash_free (pmap);

  if (_expr_has_probes) {
    list_t *tmp = list_new ();
    e = _chp_group_probes (tmp, e);
    if (!list_isempty (tmp)) {
      e = _prepend_probes (tmp, e);
    }
    list_free (tmp);
  }
  return e;
}

static act_chp_lang_t *chp_expand_1 (act_chp_lang_t *c, ActNamespace *ns, Scope *s, bool hse_mode)
{
  act_chp_lang_t *ret;
  act_chp_gc_t *gchd, *gctl, *gctmp, *tmp;
  listitem_t *li;
  ValueIdx *vx;
  int expr_has_else, expr_has_probes, expr_has_nonlocal;
  
  if (!c) return NULL;
  NEW (ret, act_chp_lang_t);
  ret->label = c->label;
  ret->space = NULL;
  ret->type = c->type;
  switch (c->type) {
  case ACT_CHP_COMMA:
  case ACT_CHP_SEMI:
    ret->u.semi_comma.cmd = list_new ();
    for (li = list_first (c->u.semi_comma.cmd); li; li = list_next (li)) {
      act_chp_lang_t *xl = chp_expand_1 ((act_chp_lang_t *)list_value (li), ns, s, hse_mode);
      list_append (ret->u.semi_comma.cmd, xl);
    }
    break;

  case ACT_CHP_COMMALOOP:
  case ACT_CHP_SEMILOOP:
    {
      int ilo, ihi;
      act_syn_loop_setup (ns, s, c->u.loop.id, c->u.loop.lo, c->u.loop.hi,
		      &vx, &ilo, &ihi);

      if (c->type == ACT_CHP_COMMALOOP) {
	ret->type = ACT_CHP_COMMA;
      }
      else {
	ret->type = ACT_CHP_SEMI;
      }
      ret->u.semi_comma.cmd = list_new ();
      for (int iter=ilo; iter <= ihi; iter++) {
	s->setPInt (vx->u.idx, iter);
	list_append (ret->u.semi_comma.cmd,
		     chp_expand_1 (c->u.loop.body, ns, s, hse_mode));
	
      }
      act_syn_loop_teardown (ns, s, c->u.loop.id, vx);
    }
    if (list_isempty (ret->u.semi_comma.cmd)) {
      list_free (ret->u.semi_comma.cmd);
      ret->type = ACT_CHP_SKIP;
    }
    break;

  case ACT_CHP_SELECT:
  case ACT_CHP_SELECT_NONDET:
  case ACT_CHP_LOOP:
  case ACT_CHP_DOLOOP:
    {
      list_t *xassign = NULL;
      gchd = NULL;
      gctl = NULL;
      expr_has_probes = 0;
      expr_has_else = 0;
      expr_has_nonlocal = 0;
      for (gctmp = c->u.gc; gctmp; gctmp = gctmp->next) {
	if (gctmp->id) {
	  int ilo, ihi;

	  act_syn_loop_setup (ns, s, gctmp->id, gctmp->lo, gctmp->hi,
			      &vx, &ilo, &ihi);
	
	  for (int iter=ilo; iter <= ihi; iter++) {
	    s->setPInt (vx->u.idx, iter);
	    NEW (tmp, act_chp_gc_t);
	    tmp->next = NULL;
	    tmp->id = NULL;
	    tmp->g = chp_expr_expand (gctmp->g, ns, s);
	    if (tmp->g  && chp_processing_macro() == 0) {
	      int tc;
	      if (hse_mode) {
		tc = act_type_expr (s, tmp->g, NULL);
	      }
	      else {
		tc = act_type_expr (s, tmp->g, NULL, 2);
	      }
	      if (tc == T_ERR) {
		act_error_ctxt (stderr);
		fprintf (stderr, "Typechecking failed on expanded expression!");
		fprintf (stderr, "\n\t%s\n", act_type_errmsg ());
		exit (1);
	      }
	    }
	    _expr_has_probes = 0;
	    tmp->g = _chp_fix_guardexpr (tmp->g, ns, s);
	    list_t *tmpl = chp_expr_unstruct (s, tmp->g);
	    if (tmpl) {
	      if (!xassign) {
		xassign = tmpl;
	      }
	      else {
		list_concat (xassign, tmpl);
		list_free (tmpl);
	      }
	    }
	    expr_has_probes = _expr_has_probes || expr_has_probes;
	    expr_has_nonlocal = expr_has_nonlocal || _expr_has_nonlocal_vars;
	    if (tmp->g && expr_is_a_const (tmp->g) && tmp->g->type == E_FALSE) {
	      FREE (tmp);
	    }
	    else {
	      tmp->s = chp_expand_1 (gctmp->s, ns, s, hse_mode);
	      q_ins (gchd, gctl, tmp);
	    }
	  }
	  act_syn_loop_teardown (ns, s, gctmp->id, vx);
	}
	else {
	  NEW (tmp, act_chp_gc_t);
	  tmp->id = NULL;
	  tmp->next = NULL;
	  tmp->g = chp_expr_expand (gctmp->g, ns, s);
	  if (tmp->g && chp_processing_macro() == 0) {
	    int tc;
	    if (hse_mode) {
	      tc = act_type_expr (s, tmp->g, NULL);
	    }
	    else {
	      tc = act_type_expr (s, tmp->g, NULL, 2);
	    }
	    if (tc == T_ERR) {
	      act_error_ctxt (stderr);
	      fprintf (stderr, "Typechecking failed on expanded expression!");
	      fprintf (stderr, "\n\t%s\n", act_type_errmsg ());
	      exit (1);
	    }
	  }
	  _expr_has_probes = 0;
	  tmp->g = _chp_fix_guardexpr (tmp->g, ns, s);
	  list_t *tmpl = chp_expr_unstruct (s, tmp->g);
	  if (tmpl) {
	    if (!xassign) {
	      xassign = tmpl;
	    }
	    else {
	      list_concat (xassign, tmpl);
	      list_free (tmpl);
	    }
	  }
	  expr_has_probes = _expr_has_probes || expr_has_probes;
	  expr_has_nonlocal = expr_has_nonlocal || _expr_has_nonlocal_vars;
	  if (!tmp->g && gctmp != c->u.gc) {
	    /*-- null guard in head is the loop shortcut --*/
	    expr_has_else = 1;
	  }
	  if (tmp->g && expr_is_a_const (tmp->g) && tmp->g->type == E_FALSE &&
	      c->type != ACT_CHP_DOLOOP) {
	    FREE (tmp);
	  }
	  else {
	    tmp->s = chp_expand_1 (gctmp->s, ns, s, hse_mode);
	    q_ins (gchd, gctl, tmp);
	  }
	}
      }
      if (!gchd) {
	/* ok this is false -> skip */
	NEW (tmp, act_chp_gc_t);
	tmp->id = NULL;
	tmp->next = NULL;
      
	tmp->g = const_expr_bool (0);
	NEW (tmp->s, act_chp_lang);
	tmp->s->type = ACT_CHP_SKIP;
	q_ins (gchd, gctl, tmp);
      }
      if (expr_has_else && expr_has_probes) {
	act_error_ctxt (stderr);
	fatal_error ("Cannot have an else clause when guards contain channels");
      }
      if (c->type == ACT_CHP_DOLOOP || c->type == ACT_CHP_LOOP) {
	if (expr_has_nonlocal) {
	  act_error_ctxt (stderr);
	  fatal_error ("Cannot have non-local variables/probes in loop guards");
	}
      }
      if (c->type != ACT_CHP_DOLOOP) {
	if (gchd->next == NULL && (!gchd->g || expr_is_a_const (gchd->g))) {
	  /* loops and selections that simplify to a single guard that
	     is constant */
	  if (c->type == ACT_CHP_LOOP) {
	    if (gchd->g && gchd->g->type == E_FALSE) {
	      /* whole thing is a skip */
	      /* XXX: need chp_free */
	      ret->u.gc = gchd;
	      act_chp_free (ret);
	      NEW (ret, act_chp_lang);
	      ret->type = ACT_CHP_SKIP;
	      return ret;
	    }
	  }
	  else {
	    if (!gchd->g || gchd->g->type == E_TRUE) {
	      /* whole thing is the body */
	    
	      FREE (ret);
	      ret = gchd->s;
	      FREE (gchd);
	      if (!ret) {
		NEW (ret, act_chp_lang);
		ret->type = ACT_CHP_SKIP;
	      }
	      return ret;
	    }
	  }
	}
      }
      ret->u.gc = gchd;
      if (xassign) {
	ret->label = NULL;
	list_append (xassign, ret);
	NEW (ret, act_chp_lang_t);
	ret->type = ACT_CHP_SEMI;
	ret->u.semi_comma.cmd = xassign;
	ret->label = c->label;
	ret->space = NULL;
      }
    }
    break;

  case ACT_CHP_SKIP:
    break;

  case ACT_CHP_ASSIGN:
  case ACT_CHP_ASSIGNSELF:
    {
    InstType *lhs, *rhs;
    Array *lhs_a, *rhs_a;

    if (!hse_mode) {
      chp_check_var (c->u.assign.id, s);
    }
    ret->u.assign.id = expand_var_write (c->u.assign.id, ns, s, hse_mode);
    {
      ActId *tmp = ret->u.assign.id->stripArray ();
      /* 
	 Check if this is a dynamic array; if it is, we just need the
	 type and nothing else
      */

      if (tmp->isDynamicDeref()) {
	/* walk through and make it a static array */
	ActId *walk = tmp;
	while (walk) {
	  if (walk->arrayInfo()) {
	    Array *x = walk->arrayInfo();
	    if (x->isDynamicDeref()) {
	      /* need to replace this with a valid array index */
	      InstType *it;
	      ActId *rest = walk->Rest();
	      walk->prune();
	      walk->setArray (NULL);

	      it = s->FullLookup (tmp, NULL);

	      Assert (it, "What?");
	      Assert (it->arrayInfo(), "What?");

	      delete x;

	      /* use the first element of the array */
	      x = it->arrayInfo()->unOffset (0);

	      walk->setArray (x);
	      walk->Append (rest);
	    }
	  }
	  walk = walk->Rest();
	}
      }

      act_connection *d = tmp->Canonical (s);
      if (d->getDir() == Type::direction::IN) {
	act_error_ctxt (stderr);
	fprintf (stderr, "Assignment to an input variable.\n");
	fprintf (stderr, "\tVariable: ");
	ret->u.assign.id->Print (stderr);
	fprintf (stderr, "\n");
	exit (1);
      }
      /*tl = */(void)(act_type_var (s, tmp, &lhs));
      delete tmp;
    }

    act_chp_macro_check (s, ret->u.assign.id);
    // XXX:
    //   STRUCT_REF should be fixed here
    //   self-assignment with structure on the right hand side should
    //   also be fixed like STRUCT_REF
    
    Expr *te = chp_expr_expand (c->u.assign.e, ns, s);

    list_t *xassign = chp_expr_unstruct (s, te);
    
    ret->u.assign.e = te;

    if (chp_processing_macro() == 0) {
      int tr = act_type_expr (s, te, NULL, 2);
      if (tr == T_ERR) {
	fprintf (stderr, "Typechecking failed on CHP assignment\n");
	fprintf (stderr, "  stmt: ");
	ret->u.assign.id->Print (stderr, NULL);
	fprintf (stderr, " := ");
	print_uexpr (stderr, c->u.assign.e);
	fprintf (stderr, "\n\t%s\n", act_type_errmsg ());
	exit (1);
      }
    }
    
    if (xassign) {
      ret->label = NULL;
      list_append (xassign, ret);
      NEW (ret, act_chp_lang_t);
      ret->type = ACT_CHP_SEMI;
      ret->u.semi_comma.cmd = xassign;
      ret->label = c->label;
      ret->space = NULL;
    }

    rhs = act_expr_insttype (s, te, NULL, 2);
    lhs_a = lhs->arrayInfo();

    if (rhs) {
      /* This is odd. But rhs can be NULL if the const bitfield
	 specification includes values that are beyond the bit-width
	 of an integer. We are currently treating this as a warning,
	 but it really should be an error.
      */
      rhs_a = rhs->arrayInfo();
      rhs->clrArray ();
      lhs->clrArray ();
      if (!type_chp_check_assignable (lhs, rhs)) {
	if (TypeFactory::isEnum (lhs) &&
	    (TypeFactory::isIntType (rhs) || TypeFactory::isPIntType (rhs))) {
	  /* okay! After expansion, enumerations get converted into
	     integers */
	}
	else {
	  act_error_ctxt (stderr);
	  fprintf (stderr, "Typechecking failed on CHP assignment\n");
	  fprintf (stderr, "  stmt: ");
	  ret->u.assign.id->Print (stderr, NULL);
	  fprintf (stderr, " := ");
	  print_uexpr (stderr, c->u.assign.e);
	  fprintf (stderr, "\n\t%s\n\t", act_type_errmsg ());
	  lhs->Print (stderr);
	  fprintf (stderr, " v/s ");
	  rhs->Print (stderr);
	  fprintf (stderr, "\n");
	  exit (1);
	}
      }
      rhs->MkArray (rhs_a);
      delete rhs;
    }
    else {
      lhs->clrArray();
    }
    lhs->MkArray (lhs_a);
    delete lhs;
    }
    
    break;
    
  case ACT_CHP_SEND:
  case ACT_CHP_RECV:
    ret->u.comm.chan = expand_var_chan (c->u.comm.chan, ns, s);
    act_chp_macro_check (s, ret->u.comm.chan);
    {
      ActId *chid;
      if (ret->u.comm.chan->isDynamicDeref()) {
        if (Act::dynamic_channel_access) {
	  act_warn_ctxt (stderr);
	  fprintf (stderr, "Dynamic channel arrays are automatically re-written.\n");
	  fprintf (stderr, "\tVariable: ");
	  ret->u.comm.chan->Print (stderr);
	  fprintf (stderr, "\n");
	  //exit (1);
	}

	// create dummy index for type-checking
	chid = ret->u.comm.chan->Clone ();
	Array *tmp_array;
	Assert (_dynamic_replace (ret->u.comm.chan, s, &tmp_array), "What!?");
	Arraystep *as = tmp_array->stepper ();
	delete chid->arrayInfo();
	chid->setArray (as->toArray ());
	delete as;
      }
      else {
	chid = ret->u.comm.chan->Clone ();
      }

      act_connection *d = chid->Canonical (s);

      if ((c->type == ACT_CHP_SEND && d->getDir() == Type::direction::IN &&
	   _chp_expanding_macro != 2) ||
	  (c->type == ACT_CHP_SEND && d->getDir() == Type::direction::OUT &&
	   _chp_expanding_macro == 2)) {
	act_error_ctxt (stderr);
	fprintf (stderr, "Send operation on an input channel.\n");
	fprintf (stderr, "\tChannel: ");
	ret->u.comm.chan->Print (stderr);
	fprintf (stderr, "\n");
	exit (1);
      }
      else if ((c->type == ACT_CHP_RECV && d->getDir() == Type::direction::OUT && _chp_expanding_macro != 2) ||
	       (c->type == ACT_CHP_RECV && d->getDir() == Type::direction::IN && _chp_expanding_macro == 2)) {
	act_error_ctxt (stderr);
	fprintf (stderr, "Receive operation on an output channel.\n");
	fprintf (stderr, "\tChannel: ");
	ret->u.comm.chan->Print (stderr);
	fprintf (stderr, "\n");
	exit (1);
      }
      delete chid;
    }
    ret->u.comm.flavor = c->u.comm.flavor;
    ret->u.comm.convert = c->u.comm.convert;
    if (c->u.comm.var) {
      ret->u.comm.var = expand_var_write (c->u.comm.var, ns, s, hse_mode);
      act_chp_macro_check (s, ret->u.comm.var);
      
      ActId *tmp = ret->u.comm.var->stripArray();

      if (tmp->isDynamicDeref()) {
	/* walk through and make it a static array */
	ActId *walk = tmp;
	while (walk) {
	  if (walk->arrayInfo()) {
	    Array *x = walk->arrayInfo();
	    if (x->isDynamicDeref()) {
	      /* need to replace this with a valid array index */
	      InstType *it;
	      ActId *rest = walk->Rest();
	      walk->prune();
	      walk->setArray (NULL);

	      it = s->FullLookup (tmp, NULL);

	      Assert (it, "What?");
	      Assert (it->arrayInfo(), "What?");

	      delete x;

	      /* use the first element of the array */
	      x = it->arrayInfo()->unOffset (0);

	      walk->setArray (x);
	      walk->Append (rest);
	    }
	  }
	  walk = walk->Rest();
	}
      }
      
      act_connection *d = tmp->Canonical (s);
      if (d->getDir() == Type::direction::IN) {
	act_error_ctxt (stderr);
	fprintf (stderr, "Communication action writes an input variable.\n");
	fprintf (stderr, "\tChannel: ");
	ret->u.comm.chan->Print (stderr);
	fprintf (stderr, "; variable: ");
	ret->u.comm.var->Print (stderr);
	fprintf (stderr, "\n");
	exit (1);
      }
      delete tmp;
    }
    else {
      ret->u.comm.var = NULL;
    }
    if (c->u.comm.e) {
      // XXX:
      //   STRUCT_REF should be fixed here
      //   self-assignment with structure on the right hand side should
      //   also be fixed like STRUCT_REF
      Expr *te = chp_expr_expand (c->u.comm.e, ns, s);
      list_t *xassign = chp_expr_unstruct (s, te);
      ret->u.comm.e = te;
      if (xassign) {
	ret->label = NULL;
	list_append (xassign, ret);
	NEW (ret, act_chp_lang_t);
	ret->type = ACT_CHP_SEMI;
	ret->u.semi_comma.cmd = xassign;
	ret->label = c->label;
	ret->space = NULL;
      }
    }
    else {
      ret->u.comm.e = NULL;
    }
    {
      Chan *ch;
      Channel *ch1;
      InstType *it;
      (void) (act_type_var (s, ret->u.comm.chan, &it));
      ch1 = dynamic_cast <Channel *> (it->BaseType());
      if (ch1) {
	ch = dynamic_cast<Chan *> (ch1->root()->BaseType ());
      }
      else {
	ch = dynamic_cast<Chan *> (it->BaseType ());
      }
      Assert (ch, "Hmm");
      
      if (ret->type == ACT_CHP_SEND) {
	if (!act_type_chan (s, ch, 1, ret->u.comm.e,
			    ret->u.comm.var, ret->u.comm.convert - 1)) {
	  act_error_ctxt (stderr);
	  fprintf (stderr, "CHP send: type-checking failed.\n\t%s\n",
		   act_type_errmsg());
	  exit (1);
	}
      }
      else {
	if (!act_type_chan (s, ch, 0, ret->u.comm.e,
			    ret->u.comm.var, ret->u.comm.convert - 1)) {
	  act_error_ctxt (stderr);
	  fprintf (stderr, "CHP send: type-checking failed.\n\t%s\n",
		   act_type_errmsg());
	  exit (1);
	}
      }
    }
    break;
    
  case ACT_CHP_FUNC:
    ret->u.func.name = c->u.func.name;
    ret->u.func.rhs = list_new ();
    {
      list_t *xassign = NULL, *tlist;
      for (li = list_first (c->u.func.rhs); li; li = list_next (li)) {
	act_func_arguments_t *arg, *ra;
	NEW (arg, act_func_arguments_t);
	ra = (act_func_arguments_t *) list_value (li);
	arg->isstring = ra->isstring;
	if (ra->isstring) {
	  arg->u.s = ra->u.s;
	}
	else {
	  arg->u.e = chp_expr_expand (ra->u.e, ns, s);
	  tlist = chp_expr_unstruct (s, arg->u.e);
	  if (tlist) {
	    if (!xassign) {
	      xassign = tlist;
	    }
	    else {
	      list_concat (xassign, tlist);
	      list_free (tlist);
	    }
	  }
	}
	list_append (ret->u.func.rhs, arg);
      }
      if (xassign) {
	ret->label = NULL;
	list_append (xassign, ret);
	NEW (ret, act_chp_lang_t);
	ret->type = ACT_CHP_SEMI;
	ret->u.semi_comma.cmd = xassign;
	ret->label = c->label;
	ret->space = NULL;
      }
    }
    break;

  case ACT_CHP_MACRO:
    {
      ActId *x = expand_var_write (c->u.macro.id, ns, s, hse_mode);
      if (x->isNamespace()) {
	act_error_ctxt (stderr);
	fatal_error ("CHP macro and namespace globals don't mix");
      }
      InstType *it = s->FullLookup (x, NULL);
      delete x;
      x = NULL;
      
	
      Assert (TypeFactory::isUserType (it), "This should have been caught earlier!");
      UserDef *u = dynamic_cast <UserDef *> (it->BaseType());
      Assert (u, "Hmm");
      UserMacro *um = u->getMacro (string_char (c->u.macro.name));
      if (!um) {
	char buf[1024];
	c->u.macro.id->sPrint (buf, 1024);
	act_error_ctxt (stderr);
	fprintf (stderr, "Macro name `%s' not found for instance `%s' (type `%s')\n",
		 string_char (c->u.macro.name), buf, u->getName());
	exit (1);
      }

      if (um->getNumPorts() !=
	  (c->u.macro.rhs ? list_length (c->u.macro.rhs) : 0)) {
	act_error_ctxt (stderr);
	fprintf (stderr, "Macro ``%s'': mismatch in number of arguments (requires %d)\n",
		 um->getName(), um->getNumPorts());
	exit (1);
      }

      /* expand all parameters */
      Scope *tsc = new Scope (s, 1);
      act_inline_table *tab;
      tab = act_inline_new (tsc, NULL, true);
      if (um->getNumPorts() > 0) {
	listitem_t *li = list_first (c->u.macro.rhs);
	for (int i=0; i < um->getNumPorts(); i++) {
	  act_inline_value eval;
	  int tr;
	  eval.is_struct = 0;
	  eval.u.val = chp_expr_expand ((Expr *)list_value (li), ns, s);

	  /* -- typecheck -- */
	  InstType *rhs;
	  tr = act_type_expr (s, eval.u.val, NULL);
	  if (tr == T_ERR) {
	    act_error_ctxt (stderr);
	    fprintf (stderr, "Typechecking failed in macro (%s) argument #%d\n", um->getName(), i);
	    fprintf (stderr, "  %s\n", act_type_errmsg());
	    exit (1);
	  }
#if 0	  
	  if (!T_BASETYPE_ISINTBOOL (tr)) {
	    act_error_ctxt (stderr);
	    fprintf (stderr, "Typechecking failed in macro (%s) argument #%d\n", um->getName(), i);
	    if (tr == T_ERR) {
	      fprintf (stderr, "  %s\n", act_type_errmsg());
	    }
	    fprintf (stderr, "\tType must be int or bool\n");
	    exit (1);
	  }
#endif
	  if ((T_BASETYPE_INT (tr) && !(TypeFactory::isIntType (um->getPortType (i)) || TypeFactory::isEnum (um->getPortType (i)))) ||
	      (T_BASETYPE_BOOL (tr) && !TypeFactory::isBoolType (um->getPortType (i)))) {
	    act_error_ctxt (stderr);
	    fprintf (stderr, "Typechecking failed in macro (%s) argument #%d\n\t", um->getName(), i);
	    fprintf (stderr, "\tint/bool mismatch\n");
	    exit (1);
	  }

	  rhs = act_expr_insttype (s, eval.u.val, NULL, 0);
	  Assert (rhs, "what?");

	  if (!type_chp_check_assignable (um->getPortType (i), rhs)) {
	    act_error_ctxt (stderr);
	    fprintf (stderr, "Typechecking failed in macro (%s) argument #%d\n\t", um->getName(), i);
	    um->getPortType (i)->Print (stderr);
	    fprintf (stderr, " v/s ");
	    rhs->Print (stderr);
	    fprintf (stderr, "\n");
	    exit (1);
	  }

	  tsc->Add (um->getPortName (i), um->getPortType (i));
	  ActId *tmp = new ActId (um->getPortName (i));
	  act_inline_setval (tab, tmp, eval);
	  delete tmp;
	  li = list_next (li);
	}
      }

      /* now bind parameters to symbols */
      FREE (ret);
      ret = um->substitute (c->u.macro.id, tab);

      /*-- re-expand, do all the checks --*/
      {
	_chp_still_in_macro++;
	int tmp = Act::double_expand;
	act_chp_lang_t *oret = ret;
	Act::double_expand = 0;
	ret = chp_expand_1 (oret, ns, s, hse_mode);
	Act::double_expand = tmp;
	act_chp_free (oret);
	_chp_still_in_macro--;
      }
      
      delete tsc;
      act_inline_free (tab);
    }
    break;

  case ACT_HSE_FRAGMENTS:
    ret->u.frag.nextlabel = c->u.frag.nextlabel;
    ret->u.frag.body = chp_expand_1 (c->u.frag.body, ns, s, hse_mode);
    ret->u.frag.next = chp_expand_1 (c->u.frag.next, ns, s, hse_mode);
    if (c->u.frag.exit_conds) {
      listitem_t *li;
      ret->u.frag.exit_conds = list_new ();
      for (li = list_first (c->u.frag.exit_conds); li; li = list_next (li)) {
	/* expr */
	list_append (ret->u.frag.exit_conds,
		     chp_expr_expand ((Expr *) list_value (li), ns, s));
	
	li = list_next (li);
	/* label */
	list_append (ret->u.frag.exit_conds, list_value (li));
      }
    }
    else {
      ret->u.frag.exit_conds = NULL;
    }
    break;
    
  default:
    fatal_error ("Unknown chp type %d", ret->type);
    break;
  }
  return ret;
}

static void _chp_print (FILE *fp, act_chp_lang_t *c, int prec = 0)
{
  int lprec;
  
  if (!c) return;

  if (c->label) {
    fprintf (fp, "%s:", c->label);
  }
  
  switch (c->type) {
  case ACT_CHP_COMMALOOP:
  case ACT_CHP_SEMILOOP:
    fprintf (fp, "(");
    if (c->type == ACT_CHP_COMMALOOP) {
      fprintf (fp, ",");
    }
    else {
      fprintf (fp, ";");
    }
    fprintf (fp, "%s", c->u.loop.id);
    fprintf (fp, ":");
    print_expr (fp, c->u.loop.lo);
    if (c->u.loop.hi) {
      fprintf (fp, "..");
      print_expr (fp, c->u.loop.hi);
    }
    fprintf (fp, ":");
    _chp_print (fp, c->u.loop.body);
    fprintf (fp, ")");
    break;
    
  case ACT_CHP_COMMA:
  case ACT_CHP_SEMI:
    {
      listitem_t *li;

      lprec = (c->type == ACT_CHP_SEMI ? 0 : 1);

      if (prec > lprec) {
	fprintf (fp, "(");
      }

      for (li = list_first (c->u.semi_comma.cmd); li; li = list_next (li)) {
	_chp_print (fp, (act_chp_lang_t *)list_value (li), lprec);
	if (list_next (li)) {
	  if (c->type == ACT_CHP_COMMA) {
	    fprintf (fp, ",");
	  }
	  else {
	    fprintf (fp, ";");
	  }
	}
      }

      if (prec > lprec) {
	fprintf (fp, ")");
      }

    }
    break;

  case ACT_CHP_LOOP:
  case ACT_CHP_DOLOOP:
    fprintf (fp, "*");
  case ACT_CHP_SELECT:
  case ACT_CHP_SELECT_NONDET:
    fprintf (fp, "[");
    if (c->type == ACT_CHP_SELECT_NONDET) {
      fprintf (fp, "|");
    }
    {
      act_chp_gc_t *gc = c->u.gc;

      if (c->type == ACT_CHP_DOLOOP) {
	fprintf (fp, " ");
	_chp_print (fp, gc->s, 0);
	fprintf (fp, " <- ");
	if (gc->g) {
	  print_uexpr (fp, gc->g);
	}
	else {
	  fprintf (fp, "true");
	}
      }
      else {
	while (gc) {
	  if (!gc->g) {
	    if (c->type == ACT_CHP_LOOP) {
	      fprintf (fp, "true");
	    }
	    else {
	      fprintf (fp, "else");
	    }
	  }
	  else {
	    print_uexpr (fp, gc->g);
	  }
	  if (gc->s) {
	    fprintf (fp, " -> ");
	    _chp_print (fp, gc->s, 0);
	  }
	  if (gc->next) {
	    fprintf (fp, " [] ");
	  }
	  gc = gc->next;
	}
      }
    }
    if (c->type == ACT_CHP_SELECT_NONDET) {
      fprintf (fp, "|");
    }
    fprintf (fp, "]");
    break;
    
  case ACT_CHP_SKIP:
    fprintf (fp, "skip");
    break;

  case ACT_CHP_ASSIGN:
  case ACT_CHP_ASSIGNSELF:
    c->u.assign.id->Print (fp);
    fprintf (fp, ":=");
    print_uexpr (fp, c->u.assign.e);
    break;
    
  case ACT_CHP_SEND:
    c->u.comm.chan->Print (fp);
    fprintf (fp, "!");
    if (c->u.comm.flavor == 1) {
      fprintf (fp, "+");
    }
    else if (c->u.comm.flavor == 2) {
      fprintf (fp, "-");
    }
    {
      if (c->u.comm.e) {
	print_uexpr (fp, c->u.comm.e);
      }
      if (c->u.comm.var) {
	fprintf (fp, "?");
	if (c->u.comm.flavor == 1) {
	  fprintf (fp, "+");
	}
	else if (c->u.comm.flavor == 2) {
	  fprintf (fp, "-");
	}
	if (c->u.comm.convert == 1) {
	  fprintf (fp, "bool(");
	}
	else if (c->u.comm.convert == 2) {
	  fprintf (fp, "int(");
	}
	c->u.comm.var->Print (fp);
	if (c->u.comm.convert != 0) {
	  fprintf (fp, ")");
	}
      }
    }
    break;
    
  case ACT_CHP_RECV:
    c->u.comm.chan->Print (fp);
    fprintf (fp, "?");
    if (c->u.comm.flavor == 1) {
      fprintf (fp, "+");
    }
    else if (c->u.comm.flavor == 2) {
      fprintf (fp, "-");
    }
    {
      if (c->u.comm.var) {
	if (c->u.comm.convert == 1) {
	  fprintf (fp, "bool(");
	}
	else if (c->u.comm.convert == 2) {
	  fprintf (fp, "int(");
	}
	c->u.comm.var->Print (fp);
	if (c->u.comm.convert != 0) {
	  fprintf (fp, ")");
	}
      }
      if (c->u.comm.e) {
	fprintf (fp, "!");
	if (c->u.comm.flavor == 1) {
	  fprintf (fp, "+");
	}
	else if (c->u.comm.flavor == 2) {
	  fprintf (fp, "-");
	}
	print_uexpr (fp, c->u.comm.e);
      }
    }
    break;

  case ACT_CHP_FUNC:
    fprintf (fp, "%s(", string_char (c->u.func.name));
    for (listitem_t *li = list_first (c->u.func.rhs); li; li = list_next (li)) {
      act_func_arguments_t *a = (act_func_arguments_t *) list_value (li);
      if (li != list_first (c->u.func.rhs)) {
	fprintf (fp, ",");
      }
      if (a->isstring) {
	fprintf (fp, "\"%s\"", string_char (a->u.s));
      }
      else {
	print_uexpr (fp, a->u.e);
      }
    }
    fprintf (fp, ")");
    break;

  case ACT_CHP_HOLE: /* to support verification */
    fprintf (fp, "_");
    break;
    
  case ACT_CHP_MACRO:
    c->u.macro.id->Print (fp);
    fprintf (fp, ".%s(", string_char (c->u.macro.name));
    if (c->u.macro.rhs) {
      listitem_t *li;
      for (li = list_first (c->u.macro.rhs); li; li = list_next (li)) {
	print_expr (fp, (Expr *)list_value (li));
	if (list_next (li)) {
	  fprintf (fp, ",");
	}
      }
    }
    fprintf (fp, ")");
    break;

  case ACT_HSE_FRAGMENTS:
    do {
      _chp_print (fp, c->u.frag.body);
      if (c->u.frag.nextlabel) {
	fprintf (fp, " : %s", c->u.frag.nextlabel);
      }
      else {
	listitem_t *li;
	fprintf (fp, " : [ ");
	for (li = list_first (c->u.frag.exit_conds); li; li = list_next (li)) {
	  print_expr (fp, (Expr *) list_value (li));
	  fprintf (fp, " -> ");
	  li = list_next (li);
	  fprintf (fp, "%s", (char *) list_value (li));
	  if (list_next (li)) {
	    fprintf (fp, " [] ");
	  }
	}
	fprintf (fp, " ] ");
      }
      c = c->u.frag.next;
      if (c) {
	fprintf (fp, "||\n%s : ", c->label);
      }
    } while (c);
    break; 
    
  default:
    fatal_error ("Unknown type");
    break;
  }
}

void chp_print (FILE *fp, act_chp_lang_t *c)
{
  _chp_print (fp, c);
}

void chp_print (FILE *fp, act_chp *chp)
{
  if (chp) {
    fprintf (fp, "chp {\n");
    chp_print (fp, chp->c);
    fprintf (fp, "\n}\n");
    //chp = chp->next;
  }
}

static void chp_check_var (ActId *id, Scope *s)
{
  if (id->isFragmented (s, true)) {
    act_error_ctxt (stderr);
    fprintf (stderr, "In CHP, fragmented access `");
    id->Print (stderr);
    fprintf (stderr, "' to base identifier `");
    id = id->unFragment (s);
    id->Print (stderr);
    fprintf (stderr, "'\n");
    fatal_error ("Cannot access channel/integer fragments in CHP!");
  }
}

static void chp_check_expr (Expr *e, Scope *s)
{
  if (!e) return;
  
  switch (e->type) {
  case E_AND:
  case E_OR:
  case E_XOR:
  case E_LT:
  case E_GT:
  case E_LE:
  case E_GE:
  case E_EQ:
  case E_NE:
  case E_PLUS:
  case E_MINUS:
  case E_MULT:
  case E_DIV: 
  case E_MOD:
  case E_LSL:
  case E_LSR:
  case E_ASR:
    chp_check_expr (e->u.e.l, s);
    chp_check_expr (e->u.e.r, s);
    break;

  case E_NOT:
  case E_COMPLEMENT:
  case E_UMINUS:
  case E_BITFIELD:
    chp_check_expr (e->u.e.l, s);
    break;

  case E_QUERY:
    chp_check_expr (e->u.e.l, s);
    chp_check_expr (e->u.e.r->u.e.l, s);
    chp_check_expr (e->u.e.r->u.e.r, s);
    break;

  case E_FUNCTION:
    Assert (!e->u.fn.r || e->u.fn.r->type == E_LT, "Function expansion");
    e = e->u.fn.r;
    while (e) {
      chp_check_expr (e->u.e.l, s);
      e = e->u.e.r;
    }
    break;

  case E_STRUCT_REF:
    // e->u.e.r is always an ID
    chp_check_expr (e->u.e.l, s);
    break;

  case E_PROBE:
    break;

  case E_VAR:
    chp_check_var ((ActId *)e->u.e.l, s);
    break;

  case E_BUILTIN_BOOL:
  case E_BUILTIN_INT:
    chp_check_expr (e->u.e.l, s);
    break;

  case E_TRUE:
  case E_FALSE:
  case E_INT:
    break;

  case E_CONCAT:
    while (e) {
      chp_check_expr (e->u.e.l, s);
      e = e->u.e.r;
    }
    break;
    
  default:
    fatal_error ("Unknown/unexpected type (%d)\n", e->type);
    break;
  }
}

void chp_check_channels (act_chp_lang_t *c, Scope *s)
{
  listitem_t *li;
  if (!c) return;
  switch (c->type) {
  case ACT_CHP_COMMA:
  case ACT_CHP_SEMI:
    for (li = list_first (c->u.semi_comma.cmd); li; li = list_next (li)) {
      chp_check_channels ((act_chp_lang_t *) list_value (li), s);
    }
    break;

  case ACT_CHP_SELECT:
  case ACT_CHP_SELECT_NONDET:
  case ACT_CHP_LOOP:
  case ACT_CHP_DOLOOP:
    for (act_chp_gc_t *gctmp = c->u.gc; gctmp; gctmp = gctmp->next) {
      chp_check_channels (gctmp->s, s);
      chp_check_expr (gctmp->g, s);
    }
    break;

  case ACT_CHP_SKIP:
    break;

  case ACT_CHP_ASSIGN:
    chp_check_var (c->u.assign.id, s);
    chp_check_expr (c->u.assign.e, s);
    break;
    
  case ACT_CHP_SEND:
  case ACT_CHP_RECV:
    if (c->u.comm.e) {
      chp_check_expr (c->u.comm.e, s);
    }
    if (c->u.comm.var) {
      chp_check_var (c->u.comm.var, s);
    }
    break;

  default:
    break;
  }
}

static act_chp_lang_t *_chp_dup (act_chp_lang_t *c,
				 ActNamespace *orig, ActNamespace *newns);

static act_chp_gc_t *_chp_gc_dup (act_chp_gc_t *gc,
				  ActNamespace *orig,
				  ActNamespace *newns)
{
  act_chp_gc_t *ret;
  if (!gc) return NULL;
  NEW (ret, act_chp_gc_t);
  ret->id = gc->id;
  if (gc->id) {
    ret->lo = expr_update (expr_predup (gc->lo), orig, newns);
    ret->hi = expr_update (expr_predup (gc->hi), orig, newns);
  }
  else {
    ret->lo = NULL;
    ret->hi = NULL;
  }
  ret->g = expr_update (expr_predup (gc->g), orig, newns);
  ret->s = _chp_dup (gc->s, orig, newns);
  ret->next = _chp_gc_dup (gc->next, orig, newns);
  
  return ret;
}

static act_chp_lang_t *_chp_dup (act_chp_lang_t *c,
				 ActNamespace *orig, ActNamespace *newns)
{
  act_chp_lang_t *ret;
  if (!c) return NULL;
  NEW (ret, act_chp_lang_t);
  ret->type = c->type;
  ret->label = c->label;
  ret->space = c->space;

  switch (c->type) {
  case ACT_CHP_COMMALOOP:
  case ACT_CHP_SEMILOOP:
    ret->u.loop.id = c->u.loop.id;
    ret->u.loop.lo = expr_update (expr_predup (c->u.loop.lo), orig, newns);
    ret->u.loop.hi = expr_update (expr_predup (c->u.loop.hi), orig, newns);
    ret->u.loop.body = _chp_dup (c->u.loop.body, orig, newns);
    break;
    
  case ACT_CHP_COMMA:
  case ACT_CHP_SEMI:
    {
      listitem_t *li;
      ret->u.semi_comma.cmd = list_dup (c->u.semi_comma.cmd);
      for (li = list_first (ret->u.semi_comma.cmd); li; li = list_next (li)) {
	list_value (li) = _chp_dup ((act_chp_lang_t *)list_value (li),
				    orig, newns);
      }
    }
    break;

  case ACT_CHP_LOOP:
  case ACT_CHP_DOLOOP:
  case ACT_CHP_SELECT:
  case ACT_CHP_SELECT_NONDET:
    ret->u.gc = _chp_gc_dup (c->u.gc, orig, newns);
    break;
    
  case ACT_CHP_SKIP:
    break;

  case ACT_CHP_ASSIGN:
  case ACT_CHP_ASSIGNSELF:
    ret->u.assign.id = c->u.assign.id->Clone (orig, newns);
    ret->u.assign.e = expr_update (expr_predup (c->u.assign.e), orig, newns);
    break;
    
  case ACT_CHP_SEND:
  case ACT_CHP_RECV:
    ret->u.comm.chan = c->u.comm.chan->Clone (orig, newns);
    ret->u.comm.flavor = c->u.comm.flavor;
    {
      if (c->u.comm.e) {
	ret->u.comm.e = expr_update (expr_predup (c->u.comm.e), orig, newns);
      }
      else {
	ret->u.comm.e = NULL;
      }
      if (c->u.comm.var) {
	ret->u.comm.var = c->u.comm.var->Clone (orig, newns);
      }
      else {
	ret->u.comm.var = NULL;
      }
      ret->u.comm.convert = ret->u.comm.convert;
    }
    break;

  case ACT_CHP_FUNC:
    ret->u.func.name = c->u.func.name;
    ret->u.func.rhs = list_dup (c->u.func.rhs);
    for (listitem_t *li = list_first (ret->u.func.rhs); li; li = list_next (li)) {
      act_func_arguments_t *a = (act_func_arguments_t *) list_value (li);
      act_func_arguments_t *ac;
      NEW (ac, act_func_arguments_t);
      ac->isstring = a->isstring;
      if (a->isstring) {
	ac->u.s = a->u.s;
      }
      else {
	ac->u.e = expr_update (expr_predup (a->u.e), orig, newns);
      }
    }
    break;

  case ACT_CHP_HOLE: /* to support verification */
    break;
    
  case ACT_CHP_MACRO:
    ret->u.macro.id = c->u.macro.id->Clone (orig, newns);
    ret->u.macro.name = c->u.macro.name;
    if (c->u.macro.rhs) {
      ret->u.macro.rhs = list_dup (c->u.macro.rhs);
      listitem_t *li;
      for (li = list_first (ret->u.macro.rhs); li; li = list_next (li)) {
	list_value (li) = expr_update (expr_predup ((Expr *)list_value (li)),
				       orig, newns);
      }
    }
    else {
      ret->u.macro.rhs = NULL;
    }
    break;

  case ACT_HSE_FRAGMENTS:
    ret->u.frag.body = _chp_dup (c->u.frag.body, orig, newns);
    ret->u.frag.nextlabel = c->u.frag.nextlabel;
    if (!c->u.frag.nextlabel) {
      listitem_t *li;
      ret->u.frag.exit_conds = list_dup (c->u.frag.exit_conds);
      for (li = list_first (ret->u.frag.exit_conds); li; li = list_next (li)) {
	list_value (li) = expr_update (expr_predup ((Expr *)list_value (li)),
				       orig, newns);
	li = list_next (li);
      }
    }
    ret->u.frag.next = _chp_dup (c->u.frag.next, orig, newns);
    break;
    
  default:
    fatal_error ("Unknown type");
    break;
  }
  return ret;
}

act_chp *chp_dup (act_chp *c, ActNamespace *orig, ActNamespace *newns)
{
  act_chp *ret;
  if (!c) return NULL;

  NEW (ret, act_chp);
  if (c->vdd) {
    ret->vdd = c->vdd->Clone (orig, newns);
  }
  else {
    ret->vdd = NULL;
  }
  if (c->gnd) {
    ret->gnd = c->gnd->Clone (orig, newns);
  }
  else {
    ret->gnd = NULL;
  }
  if (c->psc) {
    ret->psc = c->psc->Clone (orig, newns);
  }
  else {
    ret->psc = NULL;
  }
  if (c->nsc) {
    ret->nsc = c->nsc->Clone (orig, newns);
  }
  else {
    ret->nsc = NULL;
  }
  ret->is_synthesizable = c->is_synthesizable;
  ret->c = _chp_dup (c->c, orig, newns);
  return ret;
}

static void _chp_fixglobals (act_chp_lang_t *c,
			     ActNamespace *cur, ActNamespace *orig);

static void _chp_gc_fixglobals (act_chp_gc_t *gc,
				ActNamespace *cur,
				ActNamespace *orig)
{
  while (gc) {
    if (gc->id) {
      gc->lo = expr_globalids (gc->lo, cur, orig);
      gc->hi = expr_globalids (gc->hi, cur, orig);
    }
    gc->g = expr_globalids (gc->g, cur, orig);
    _chp_fixglobals (gc->s, cur, orig);
    gc = gc->next;
  }
}

void _chp_fixglobals (act_chp_lang_t *c, ActNamespace *cur, ActNamespace *orig)
{
  if (!c) return;

  switch (c->type) {
  case ACT_CHP_COMMALOOP:
  case ACT_CHP_SEMILOOP:
    c->u.loop.lo = expr_globalids (c->u.loop.lo, cur, orig);
    c->u.loop.hi = expr_globalids (c->u.loop.hi, cur, orig);
    _chp_fixglobals (c->u.loop.body, cur, orig);
    break;
    
  case ACT_CHP_COMMA:
  case ACT_CHP_SEMI:
    {
      listitem_t *li;
      for (li = list_first (c->u.semi_comma.cmd); li; li = list_next (li)) {
	_chp_fixglobals ((act_chp_lang_t *) list_value (li), cur, orig);
      }
    }
    break;

  case ACT_CHP_LOOP:
  case ACT_CHP_DOLOOP:
  case ACT_CHP_SELECT:
  case ACT_CHP_SELECT_NONDET:
    _chp_gc_fixglobals (c->u.gc, cur, orig);
    break;
    
  case ACT_CHP_SKIP:
    break;

  case ACT_CHP_ASSIGN:
  case ACT_CHP_ASSIGNSELF:
    c->u.assign.id = c->u.assign.id->qualifyGlobals (cur, orig);
    c->u.assign.e = expr_globalids (c->u.assign.e, cur, orig);
    break;
    
  case ACT_CHP_SEND:
  case ACT_CHP_RECV:
    c->u.comm.chan = c->u.comm.chan->qualifyGlobals (cur, orig);
    c->u.comm.e = expr_globalids (c->u.comm.e, cur, orig);
    if (c->u.comm.var) {
      c->u.comm.var = c->u.comm.var->qualifyGlobals (cur, orig);
    }
    break;

  case ACT_CHP_FUNC:
    for (listitem_t *li = list_first (c->u.func.rhs); li; li = list_next (li)) {
      act_func_arguments_t *a = (act_func_arguments_t *) list_value (li);
      if (a->isstring) {
	//
      }
      else {
	a->u.e = expr_globalids (a->u.e, cur, orig);
      }
    }
    break;

  case ACT_CHP_HOLE: /* to support verification */
    break;
    
  case ACT_CHP_MACRO:
    c->u.macro.id = c->u.macro.id->qualifyGlobals (cur, orig);
    if (c->u.macro.rhs) {
      listitem_t *li;
      for (li = list_first (c->u.macro.rhs); li; li = list_next (li)) {
	list_value (li) = expr_globalids ((Expr *)list_value (li), cur, orig);
      }
    }
    break;

  case ACT_HSE_FRAGMENTS:
    _chp_fixglobals (c->u.frag.body, cur, orig);
    if (!c->u.frag.nextlabel) {
      listitem_t *li;
      for (li = list_first (c->u.frag.exit_conds); li; li = list_next (li)) {
	list_value (li) = expr_globalids ((Expr *)list_value (li), cur, orig);
	li = list_next (li);
      }
    }
    _chp_fixglobals (c->u.frag.next, cur, orig);
    break;
    
  default:
    fatal_error ("Unknown type");
    break;
  }
  return;
}

void chp_fixglobals (act_chp *c, ActNamespace *cur, ActNamespace *orig)
{
  if (!c) return;

  if (c->vdd) {
    c->vdd = c->vdd->qualifyGlobals (cur, orig);
  }
  if (c->gnd) {
    c->gnd = c->gnd->qualifyGlobals (cur, orig);
  }
  if (c->psc) {
    c->psc = c->psc->qualifyGlobals (cur, orig);
  }
  if (c->nsc) {
    c->nsc = c->nsc->qualifyGlobals (cur, orig);
  }
  _chp_fixglobals (c->c, cur, orig);
}

void chp_fixglobals (act_chp_lang_t *c, ActNamespace *cur, ActNamespace *orig)
{
  _chp_fixglobals (c, cur, orig);
}

static act_chp_lang_t *chp_update_bw (act_chp_lang_t *c, Scope *s)
{
  act_chp_lang_t *ret;
  act_chp_gc_t *gchd, *gctl, *gctmp, *tmp;
  listitem_t *li;
  ValueIdx *vx;
  
  if (!c) return NULL;
  NEW (ret, act_chp_lang_t);
  ret->label = c->label;
  ret->space = NULL;
  ret->type = c->type;
  switch (c->type) {
  case ACT_CHP_COMMA:
  case ACT_CHP_SEMI:
    ret->u.semi_comma.cmd = list_new ();
    for (li = list_first (c->u.semi_comma.cmd); li; li = list_next (li)) {
      act_chp_lang_t *xl = chp_update_bw ((act_chp_lang_t *)list_value (li), s);
      list_append (ret->u.semi_comma.cmd, xl);
    }
    break;

  case ACT_CHP_SELECT:
  case ACT_CHP_SELECT_NONDET:
  case ACT_CHP_LOOP:
  case ACT_CHP_DOLOOP:
    {
      gchd = NULL;
      gctl = NULL;
      for (gctmp = c->u.gc; gctmp; gctmp = gctmp->next) {
	Assert (!gctmp->id, "What?");
	NEW (tmp, act_chp_gc_t);
	tmp->id = NULL;
	tmp->next = NULL;
	tmp->g = expr_bw_adjust (1, gctmp->g, s);
	if (!tmp->g && gctmp != c->u.gc) {
	  /*-- null guard in head is the loop shortcut --*/
	}
	if (tmp->g && expr_is_a_const (tmp->g) && tmp->g->type == E_FALSE &&
	    c->type != ACT_CHP_DOLOOP) {
	  FREE (tmp);
	}
	else {
	  tmp->s = chp_update_bw (gctmp->s, s);
	  q_ins (gchd, gctl, tmp);
	}
      }
      if (!gchd) {
	/* ok this is false -> skip */
	NEW (tmp, act_chp_gc_t);
	tmp->id = NULL;
	tmp->next = NULL;
      
	tmp->g = const_expr_bool (0);
	NEW (tmp->s, act_chp_lang);
	tmp->s->type = ACT_CHP_SKIP;
	q_ins (gchd, gctl, tmp);
      }
      if (c->type != ACT_CHP_DOLOOP) {
	if (gchd->next == NULL && (!gchd->g || expr_is_a_const (gchd->g))) {
	  /* loops and selections that simplify to a single guard that
	     is constant */
	  if (c->type == ACT_CHP_LOOP) {
	    if (gchd->g && gchd->g->type == E_FALSE) {
	      /* whole thing is a skip */
	      /* XXX: need chp_free */
	      ret->u.gc = gchd;
	      act_chp_free (ret);
	      NEW (ret, act_chp_lang);
	      ret->type = ACT_CHP_SKIP;
	      return ret;
	    }
	  }
	  else {
	    if (!gchd->g || gchd->g->type == E_TRUE) {
	      /* whole thing is the body */
	      FREE (ret);
	      ret = gchd->s;
	      FREE (gchd);
	      if (!ret) {
		NEW (ret, act_chp_lang);
		ret->type = ACT_CHP_SKIP;
	      }
	      return ret;
	    }
	  }
	}
      }
      ret->u.gc = gchd;
    }
    break;

  case ACT_CHP_SKIP:
    break;

  case ACT_CHP_ASSIGN:
  case ACT_CHP_ASSIGNSELF:
    {
      ret->u.assign.id = c->u.assign.id->Clone ();
      
      InstType *xit;
      int dum;
      dum = act_type_var (s, ret->u.assign.id, &xit);
      int width = TypeFactory::bitWidth (xit);
      ret->u.assign.e = expr_bw_adjust (width, c->u.assign.e, s);
    }
    break;
    
  case ACT_CHP_SEND:
  case ACT_CHP_RECV:
    ret->u.comm.chan = c->u.comm.chan->Clone ();
    ret->u.comm.flavor = c->u.comm.flavor;
    ret->u.comm.convert = c->u.comm.convert;
    if (c->u.comm.var) {
      ret->u.comm.var = c->u.comm.var->Clone ();
    }
    else {
      ret->u.comm.var = NULL;
    }
    if (c->u.comm.e) {
      InstType *xit;
      int dum = act_type_var (s, c->u.comm.chan, &xit);
      int width = TypeFactory::bitWidth (xit);
      ret->u.comm.e = expr_bw_adjust (width, c->u.comm.e, s);
    }
    else {
      ret->u.comm.e = NULL;
    }
    break;
    
  case ACT_CHP_FUNC:
    ret->u.func.name = c->u.func.name;
    ret->u.func.rhs = list_new ();
    {
      list_t *xassign = NULL, *tlist;
      for (li = list_first (c->u.func.rhs); li; li = list_next (li)) {
	act_func_arguments_t *arg, *ra;
	NEW (arg, act_func_arguments_t);
	ra = (act_func_arguments_t *) list_value (li);
	arg->isstring = ra->isstring;
	if (ra->isstring) {
	  arg->u.s = ra->u.s;
	}
	else {
	  arg->u.e = expr_dup (ra->u.e);
	}
	list_append (ret->u.func.rhs, arg);
      }
    }
    break;

  case ACT_HSE_FRAGMENTS:
    ret->u.frag.nextlabel = c->u.frag.nextlabel;
    ret->u.frag.body = chp_update_bw (c->u.frag.body, s);
    ret->u.frag.next = chp_update_bw (c->u.frag.next, s);
    if (c->u.frag.exit_conds) {
      listitem_t *li;
      ret->u.frag.exit_conds = list_new ();
      for (li = list_first (c->u.frag.exit_conds); li; li = list_next (li)) {
	/* expr */
	list_append (ret->u.frag.exit_conds, expr_dup ((Expr *) list_value (li)));
	li = list_next (li);
	/* label */
	list_append (ret->u.frag.exit_conds, list_value (li));
      }
    }
    else {
      ret->u.frag.exit_conds = NULL;
    }
    break;
    
  default:
    fatal_error ("Unknown chp type %d", ret->type);
    break;
  }
  return ret;
}


static bool _is_boolean_basevar (ActId *id, Scope *s)
{
  int tv = act_type_var (s, id, NULL);
  if (T_BASETYPE_BOOL (tv)) {
    return true;
  }
  else {
    return false;
  }
}

static bool _dynamic_replace (ActId *id, Scope *s, Array **ret_a)
{
  if (!id) return false;
  
  if (id->isDynamicDeref ()) {
    ActId *rest = id->Rest ();
    Array *a = id->arrayInfo();
    id->setArray (NULL);
    if (rest) {
      id->prune ();
    }
    InstType *it = act_actual_insttype (s, id, NULL, 1);
    id->setArray (a);
    if (rest) {
      id->Append (rest);
    }
    Assert (it->arrayInfo(), "What?!");
    if (TypeFactory::isChanType (it) ||
	(it->arrayInfo()->size() <=
	 config_get_int ("act.decomp.mem_threshold"))) {
      if (ret_a) {
	*ret_a = it->arrayInfo();
      }
      return true;
    }
  }
  if (ret_a) {
    *ret_a = NULL;
  }
  return false;
}


static Expr *_create_match_expr (Array *orig, Array *const_idx)
{
  Expr *ret = NULL;
  Expr *tmp;
  Assert (orig && const_idx, "What?");
  Assert (orig->nDims() == const_idx->nDims(), "Dimension mismatch?");
  for (int i=0; i < orig->nDims(); i++) {
    NEW (tmp, Expr);
    tmp->type = E_EQ;
    tmp->u.e.l = expr_dup (orig->getDeref (i));
    tmp->u.e.r = expr_dup (const_idx->getDeref (i));

    if (!ret) {
      ret = tmp;
    }
    else {
      Expr *cur = ret;
      NEW (ret, Expr);
      ret->type = E_AND;
      ret->u.e.l = cur;
      ret->u.e.r = tmp;
    }
  }
  return ret;
}

/*
 * In-place replacement of expressions with dynamic arrays
 */
static void chp_update_dynarray_expr (Expr *e, Scope *s)
{
  int orig_type;
  
  if (!e) return;
  switch (e->type) {
  case E_INT:
  case E_TRUE:
  case E_FALSE:
  case E_REAL:
  case E_PSTRUCT:

    break;

  case E_FUNCTION:
  case E_USERMACRO:
    chp_update_dynarray_expr (e->u.fn.r, s);
    break;

  case E_VAR:
  case E_PROBE:
    if (e->u.e.l) {
      Array *type_arr;
      ActId *id = (ActId *)e->u.e.l;
      if (id->arrayInfo()) {
	for (int i=0; i < id->arrayInfo()->nDims(); i++) {
	  chp_update_dynarray_expr (id->arrayInfo()->getDeref (i), s);
	}
      }

      orig_type = e->type;
      
      if (_dynamic_replace (id, s, &type_arr)) {
	bool conv_query = true;
	Expr *pieces;

	if (e->type == E_PROBE || _is_boolean_basevar (id, s)) {
	  conv_query = false;
	}
	
	Assert (type_arr, "What?");
	//
	// if E_VAR and boolean or eprobe, use
	//    (i1=0&i2=0&x[0][0] & ... )
	// else use query expression
	//

	if (type_arr->size() == 0) {
	  act_warn_ctxt (stderr);
	  warning ("Zero-size array?");
	  fprintf (stderr, " ID: ");
	  id->Print (stderr);
	  fprintf (stderr, "\n");
	  return;
	}

	if (type_arr->size() == 1) {
	  /* just pick the fixed element */
	  Arraystep *as = type_arr->stepper();
	  Array *xa = as->toArray ();
	  ActId *tmpid;
	  tmpid = id->Clone ();
	  Assert (tmpid->arrayInfo(), "What?");
	  delete tmpid->arrayInfo();
	  tmpid->setArray (xa);
	  Expr *tmpe = (orig_type == E_VAR ?
			act_expr_var (tmpid) : act_expr_probe (tmpid));
	  delete as;
	  *e = *tmpe;
	  return;
	}

	if (conv_query) {
	  e->type = E_QUERY;
	  e->u.e.l = NULL;
	  e->u.e.r = NULL;
	}
	else {
	  e->type = E_OR;
	  e->u.e.l = NULL;
	  e->u.e.r = NULL;
	}
	pieces = e;
	
	Arraystep *as = type_arr->stepper();
	while (!as->isend()) {
	  Expr *cmp;
	  Array *xa = as->toArray ();

	  // generate expression (id = ref & id = ref & ...)
	  cmp = _create_match_expr (id->arrayInfo(), xa);

	  // we use xa!
	  ActId *tmpid;
	  tmpid = id->Clone ();
	  Assert (tmpid->arrayInfo(), "What?");
	  delete tmpid->arrayInfo();
	  tmpid->setArray (xa);

	  Expr *enew = (orig_type == E_VAR ?
			act_expr_var (tmpid) : act_expr_probe (tmpid));
	  
	  if (conv_query) {

	    if (pieces->type == E_QUERY) {
	      // top
	      //  cmp ? v[xa] : NULL
	      e->u.e.l = cmp;
	      NEW (e->u.e.r, Expr);
	      pieces = e->u.e.r;
	      pieces->type = E_COLON;
	      pieces->u.e.l = enew;
	      pieces->u.e.r = NULL;

	      as->step ();
	    }
	    else {
	      Assert (pieces->type == E_COLON, "Hmm");
	      Assert (pieces->u.e.r == NULL, "What?");
	      as->step ();
	      // if I am the last, then we use pieces->u.e.r
	      if (as->isend()) {
		pieces->u.e.r = enew;
		// unused cmp
		expr_ex_free (cmp);
	      }
	      else {
		NEW (pieces->u.e.r, Expr);
		pieces = pieces->u.e.r;
		pieces->type = E_QUERY;
		pieces->u.e.l = cmp;
		NEW (pieces->u.e.r, Expr);
		pieces = pieces->u.e.r;
		pieces->type = E_COLON;
		pieces->u.e.l = enew;
		pieces->u.e.r = NULL;
	      }
	    }
	  }
	  else {
	    Expr *chunk;
	    NEW (chunk, Expr);
	    chunk->type = E_AND;
	    chunk->u.e.l  = cmp;
	    chunk->u.e.r = enew;
	    if (!pieces->u.e.l) {
	      pieces->u.e.l = chunk;
	    }
	    else if (!pieces->u.e.r) {
	      pieces->u.e.r = chunk;
	    }
	    else {
	      NEW (pieces, Expr);
	      pieces->type = E_OR;
	      pieces->u.e.l = e->u.e.r;
	      pieces->u.e.r = chunk;
	      e->u.e.r = pieces;
	      pieces = e;
	    }
	    as->step ();
	  }
	}
	delete as;
      }
    }
    break;

  case E_RAWFREE:
    break;

  default:
    if (e->u.e.l) chp_update_dynarray_expr (e->u.e.l, s);
    if (e->u.e.r) chp_update_dynarray_expr (e->u.e.r, s);
    break;
  }
  return;
}

static bool _is_complex (Expr *e)
{
  if (!e) return false;
  if (expr_is_a_const (e)) return false;
  if (e->type == E_VAR) return false;
  return true;
}

static void chp_update_dynarray (act_chp_lang_t *c, Scope *s);

static void chp_update_dynarray_comm (act_chp_lang_t *c, Scope *s)
{
  act_chp_lang_t *orig = c;
  InstType *xit;
  Array *type_arr;
  
  Assert (c->type == ACT_CHP_SEND || c->type == ACT_CHP_RECV, "What?!");
  
  if (c->u.comm.e) {
    xit = act_expr_insttype_ex (s, c->u.comm.e, 2);
  }
  else {
    xit = NULL;
  }
  chp_update_dynarray_expr (c->u.comm.e, s);

  // extract any dynamic variable
  if (_dynamic_replace (c->u.comm.var, s, &type_arr)) {
    InstType *eit;
    act_type_var (s, c->u.comm.var, &eit);
    Assert (eit, "Hmm");
    if (eit->arrayInfo()) {
      eit = new InstType (eit, 1);
    }
    eit->MkCached ();
    ActId *tmp_id = _gen_chp_fresh_var (s, eit);
    act_chp_lang_t *ctmp;
    NEW (ctmp, act_chp_lang_t);
    ctmp->type = ACT_CHP_ASSIGN;
    ctmp->space = NULL;
    ctmp->label = NULL;
    ctmp->u.assign.id = c->u.comm.var;
    ctmp->u.assign.e = act_expr_var (tmp_id);
    chp_update_dynarray (ctmp, s);

    list_t *l = list_new ();
    list_append (l, ctmp);

    NEW (ctmp, act_chp_lang_t);
	  
    *ctmp = *c;
    ctmp->space = NULL;
    ctmp->label = NULL;
    ctmp->u.comm.var = tmp_id->Clone ();
    list_append_head (l, ctmp);
    c->type = ACT_CHP_SEMI;
    c->u.semi_comma.cmd = l;
    orig = ctmp;
  }

  // now see if the channel is a dynamic array
  if (_dynamic_replace (orig->u.comm.chan, s, &type_arr)) {
    if (type_arr->size() == 0) {
      act_warn_ctxt (stderr);
      warning ("Zero-size array?");
      fprintf (stderr, " Channel ID: ");
      orig->u.comm.chan->Print (stderr);
      fprintf (stderr, "\n");
      return;
    }

    if (type_arr->size() == 1) {
      // index is fixed!
      Arraystep *as = type_arr->stepper ();
      Array *xa = as->toArray ();
      orig->u.comm.chan->setArray (xa);
      delete as;
      return;
    }

    // ok we need a selection with a bunch of stuff!
    Expr *tmp_expr_id;
    if (_is_complex (orig->u.comm.e)) {
      // create an assignment
      act_chp_lang_t *tmp;
      NEW (tmp, act_chp_lang_t);
      tmp->space = NULL;
      tmp->label = NULL;
      tmp->type = ACT_CHP_ASSIGN;
      tmp->u.assign.e = orig->u.comm.e;
      xit->MkCached ();
      tmp->u.assign.id = _gen_chp_fresh_var (s, xit);

      tmp_expr_id = act_expr_var (tmp->u.assign.id);
      
      if (orig != c) {
	list_append_head (c->u.semi_comma.cmd, tmp);
      }
      else {
	act_chp_lang_t *ctmp;
	NEW (ctmp, act_chp_lang_t);
	*ctmp = *c;
	ctmp->space = NULL;
	ctmp->label = NULL;
	c->type = ACT_CHP_SEMI;
	c->u.semi_comma.cmd = list_new ();
	list_append (c->u.semi_comma.cmd, tmp);
	list_append (c->u.semi_comma.cmd, ctmp);
	orig = ctmp;
      }
    }
    else {
      tmp_expr_id = orig->u.comm.e;
    }
    // now convert this into a selection!
    act_chp_lang_t tmp = *orig;
    orig->type = ACT_CHP_SELECT;
    orig->u.gc = NULL;

    Arraystep *as = type_arr->stepper ();
    while (!as->isend()) {
      Expr *cmp;
      Array *xa = as->toArray ();
      act_chp_gc *tgc;

      cmp = _create_match_expr (tmp.u.comm.chan->arrayInfo(), xa);
	
      ActId *tmpid = tmp.u.comm.chan->Clone();
      Assert (tmpid->arrayInfo(), "Hmm");
      delete tmpid->arrayInfo();
      tmpid->setArray (xa);

      if (!orig->u.gc) {
	NEW (orig->u.gc, act_chp_gc_t);
	tgc = orig->u.gc;
      }
      else {
	NEW (tgc->next, act_chp_gc_t);
	tgc = tgc->next;
      }
      tgc->id = NULL;
      tgc->next = NULL;
      tgc->g = cmp;
      NEW (tgc->s, act_chp_lang_t);
      tgc->s->label = NULL;
      tgc->s->space = NULL;
      tgc->s->type = tmp.type;
      tgc->s->u.comm = tmp.u.comm;
      tgc->s->u.comm.chan = tmpid;
      tgc->s->u.comm.e = expr_dup (tmp_expr_id);
      if (tmp.u.comm.var) {
	tgc->s->u.comm.var = tmp.u.comm.var->Clone ();
      }
      else {
	tgc->s->u.comm.var = NULL;
      }
      as->step ();
    }
    delete as;
  }
}

static void chp_update_dynarray (act_chp_lang_t *c, Scope *s)
{
  listitem_t *li;
  Array *type_arr;
  InstType *xit;
  act_chp_lang_t *orig;
  
  if (!c) return;
  switch (c->type) {
  case ACT_CHP_COMMA:
  case ACT_CHP_SEMI:
    for (li = list_first (c->u.semi_comma.cmd); li; li = list_next (li)) {
      chp_update_dynarray ((act_chp_lang_t *)list_value (li), s);
    }
    break;

  case ACT_CHP_SELECT:
  case ACT_CHP_SELECT_NONDET:
  case ACT_CHP_LOOP:
  case ACT_CHP_DOLOOP:
    for (act_chp_gc_t *gctmp = c->u.gc; gctmp; gctmp = gctmp->next) {
      chp_update_dynarray_expr (gctmp->g, s);
      chp_update_dynarray (gctmp->s, s);
    }
    break;

  case ACT_CHP_SKIP:
    break;

  case ACT_CHP_ASSIGN:
  case ACT_CHP_ASSIGNSELF:
    xit = act_expr_insttype_ex (s, c->u.assign.e, 2);
    chp_update_dynarray_expr (c->u.assign.e, s);
    if (_dynamic_replace (c->u.assign.id, s, &type_arr)) {
      act_chp_lang_t tmp;

      Assert (type_arr, "What?");
      
      if (type_arr->size() == 0) {
	act_warn_ctxt (stderr);
	warning ("Zero-size array?");
	fprintf (stderr, " ID: ");
	c->u.assign.id->Print (stderr);
	fprintf (stderr, "\n");
	return;
      }
      if (type_arr->size() == 1) {
	// index is fixed!
	Arraystep *as = type_arr->stepper ();
	Array *xa = as->toArray ();
	c->u.assign.id->setArray (xa);
	delete as;
	return;
      }

      // we translate this as:
      // 1. fv := e;
      // 2. [ selection ]
      //
      // if e is complex; otherwise just as a selection

      tmp = *c;

      act_chp_lang_t *tl;
      Expr *tmp_expr_id;

      if (_is_complex (tmp.u.assign.e)) {
	c->type = ACT_CHP_SEMI;
	c->u.semi_comma.cmd = list_new ();

	NEW (tl, act_chp_lang_t);
	tl->label = NULL;
	tl->space = NULL;
	tl->type = ACT_CHP_ASSIGN;
	xit->MkCached ();
	tl->u.assign.id = _gen_chp_fresh_var (s, xit);
	tl->u.assign.e = tmp.u.assign.e;

	tmp_expr_id = act_expr_var (tl->u.assign.id);

	list_append (c->u.semi_comma.cmd, tl);

	NEW (tl, act_chp_lang_t);
	list_append (c->u.semi_comma.cmd, tl);
	tl->label = NULL;
	tl->space = NULL;
      }
      else {
	tl = c;
	tmp_expr_id = tmp.u.assign.e;
      }
	
      tl->type = ACT_CHP_SELECT;
      tl->u.gc = NULL;

      Arraystep *as = type_arr->stepper ();
      while (!as->isend()) {
	Expr *cmp;
	Array *xa = as->toArray ();
	act_chp_gc *tgc;

	cmp = _create_match_expr (tmp.u.assign.id->arrayInfo(), xa);
	
	ActId *tmpid = tmp.u.assign.id->Clone();
	Assert (tmpid->arrayInfo(), "Hmm");
	delete tmpid->arrayInfo();
	tmpid->setArray (xa);

	if (!tl->u.gc) {
	  NEW (tl->u.gc, act_chp_gc_t);
	  tgc = tl->u.gc;
	}
	else {
	  NEW (tgc->next, act_chp_gc_t);
	  tgc = tgc->next;
	}
	tgc->id = NULL;
	tgc->next = NULL;
	tgc->g = cmp;
	NEW (tgc->s, act_chp_lang_t);
	tgc->s->label = NULL;
	tgc->s->space = NULL;
	tgc->s->type = tmp.type;
	tgc->s->u.assign.id = tmpid;
	tgc->s->u.assign.e = expr_dup (tmp_expr_id);
	as->step ();
      }
      delete as;
    }
    break;
    
  case ACT_CHP_SEND:
  case ACT_CHP_RECV:
    chp_update_dynarray_comm (c, s);
    break;
    
  case ACT_CHP_FUNC:
    for (li = list_first (c->u.func.rhs); li; li = list_next (li)) {
      act_func_arguments_t *ra;
      ra = (act_func_arguments_t *) list_value (li);
      if (!ra->isstring) {
	chp_update_dynarray_expr (ra->u.e, s);
      }
    }
    break;

  case ACT_HSE_FRAGMENTS:
    break;
    
  default:
    fatal_error ("Unknown chp type %d", c->type);
    break;
  }
  return;
}


act_chp_lang_t *chp_expand (act_chp_lang_t *c, ActNamespace *ns, Scope *s)
{
  config_set_default_int ("act.decomp.mem_threshold", 16);
  if (!in_chp) {
    in_chp = list_new ();
  }
  stack_ipush (in_chp, 1);
  act_chp_lang_t *cnew = chp_expand_1 (c, ns, s, false);
  if (!_chp_expanding_macro) {
    chp_update_dynarray (cnew, s);
    cnew = chp_update_bw (cnew, s);
  }
  stack_ipop (in_chp);
  
  return cnew;
}

act_chp_lang_t *hse_expand (act_chp_lang_t *c, ActNamespace *ns, Scope *s)
{
  if (!in_chp) {
    in_chp = list_new ();
  }
  stack_ipush (in_chp, 0);
  act_chp_lang_t *cnew = chp_expand_1 (c, ns, s, true);
#if 0  
  if (!_chp_expanding_macro) {
    cnew = chp_update_bw (cnew, s);
  }
#endif
  stack_ipop (in_chp);
  
  return cnew;
}


act_chp *hse_expand (act_chp *c, ActNamespace *ns, Scope *s)
{
  return chp_or_hse_expand (c, ns, s, false);
}
