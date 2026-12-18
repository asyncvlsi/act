/*************************************************************************
 *
 *  This file is part of the ACT library
 *
 *  Copyright (c) 2017-2019 Rajit Manohar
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
#include <stdio.h>
#include <act/act.h>
#include <act/types.h>
#include <act/iter.h>
#include <string.h>
#include <common/misc.h>
#include <common/hash.h>

const char *act_builtin_method_name[ACT_NUM_STD_METHODS] =
  { "set", "get", "send_rest", "recv_rest", "send_up", "recv_up",
    "send_init", "recv_init" };

const char *act_builtin_method_expr[ACT_NUM_EXPR_METHODS] =
  { "send_probe", "recv_probe" };

const int act_builtin_method_boolret[ACT_NUM_EXPR_METHODS] =  { 1, 1 };

/*------------------------------------------------------------------------
 *
 *  Parameter types (preal, pbool, pint, ptype)
 *
 *------------------------------------------------------------------------
 */
void Type::Init ()
{
  TypeFactory::Init();
}

const char *UserDef::getName()
{
  return name;
}

char *UserDef::getFullName()
{
  if (_ns == NULL || _ns == ActNamespace::Global()) {
    return Strdup (name);
  }
  else {
    char *tmp = _ns->Name(true);
    char *buf;
    int l = strlen (tmp) + strlen (name) + 1;
    MALLOC (buf, char, l);
    snprintf (buf, l, "%s%s", tmp + 2, name);
    FREE (tmp);
    return buf;
  }
}

void UserDef::printActName (FILE *fp)
{
  int i = 0;
  int in_param = 0;

  while (name[i]) {
    if (!in_param && name[i] != '<') {
      fputc (name[i], fp);
    }
    else if (in_param) {
      if (name[i] == 't' && name[i-1] == ',') {
	fprintf (fp, "true");
      }
      else if (name[i] == 'f' && name[i-1] == ',') {
	fprintf (fp, "false");
      }
      else {
	fputc (name[i], fp);
      }
    }
    else {
      /* name[i] == '<' */
      if (name[i+1] != '>') {
	fputc (name[i], fp);
	in_param = 1;
      }
      else {
	return;
      }
    }
    i++;
  }
}

void UserDef::snprintActName (char *buf, int sz)
{
  int i = 0;
  int in_param = 0;
  int pos = 0;

  buf[pos] = '\0';
  while (name[i]) {
    if (!in_param && name[i] != '<') {
      if (pos < sz-1) {
	buf[pos++] = name[i];
      }
    }
    else if (in_param) {
      if ((name[i] == 't' || name[i] == 'f') &&
	  (name[i-1] == ',' || name[i-1] == '{' ||
	   name[i-1] == '<' || name[i-1] == '(') &&
	  (!name[i+1] || name[i+1] == ',' || name[i+1] == '}' ||
	   name[i+1] == '>' || name[i+1] == ')')) {
	if (name[i] == 't') {
	  snprintf (buf+pos, sz-pos-1, "true");
	}
	else {
	  snprintf (buf+pos, sz-pos-1, "false");
	}
	pos += strlen (buf+pos);
      }
      else {
	if (pos < sz-1) {
	  buf[pos++] = name[i];
	}
      }
    }
    else {
      /* name[i] == '<' */
      if (name[i+1] != '>') {
	if (pos < sz-1) {
	  buf[pos++] = name[i];
	}
	in_param = 1;
      }
      else {
	buf[pos] = '\0';
	return;
      }
    }
    i++;
  }
  buf[pos] = '\0';
}

int UserDef::AddMetaParam (InstType *t, const char *id, AExpr *ae)
{
  int i;

  for (i=0; i < nt; i++) {
    if (strcmp (pn[i], id) == 0) {
      return 0;
    }
  }

  //printf ("ADD: %s to userdef: %p\n", id, this);

  if (!I->Add (id, t)) {
    return 0;
  }
  if (expanded) {
    ValueIdx *vx = I->LookupVal (id);
    Assert (vx, "What?");
    /* port parameters are immutable */
    vx->immutable = 1;
  }

  nt++;
  
  if (pn) {
    REALLOC (pn, const char *, nt);
  }
  else {
    NEW (pn, const char *);
  }
  pn[nt-1] = id;

  if (pt) {
    REALLOC (pt, InstType *, nt);
  }
  else {
    NEW (pt, InstType *);
  }
  pt[nt-1] = t;

  if (pdefault) {
    REALLOC (pdefault, AExpr *, nt);
  }
  else {
    NEW (pdefault, AExpr *);
  }
  pdefault[nt-1] = ae;

  return 1;
}



const char *UserDef::getPortName (int pos) const
{
  if (pos < 0) {
    pos = -pos;
    Assert (1 <= pos && pos < 1+getNumParams(), "Invalid pos!");
    return pn[pos-1];
  }
  else {
    Assert (0 <= pos && pos < getNumPorts(), "Invalid pos!");
    return port_n[pos];
  }
}

InstType *UserDef::getPortType (int pos) const
{
  if (pos < 0) {
    pos = -pos;
    Assert (1 <= pos && pos < 1+getNumParams(), "Invalid pos!");
    return pt[pos-1];
  }
  else {
    Assert (0 <= pos && pos < getNumPorts(), "Invalid pos!");
    return port_t[pos];
  }
}

void UserDef::refinePortType (int pos, InstType *u)
{
  Assert (pos >= 0, "Can't refine parameter types");
  Assert (pos < getNumPorts(), "Invalid pos!");
  port_t[pos] = port_t[pos]->refineBaseType (u, false);
}

int UserDef::AddPort (InstType *t, const char *id)
{
  int i;
  
  /*printf ("ADDport: %s to scope %x\n", id, I);*/

  for (i=0; i < nt; i++) {
    if (strcmp (pn[i], id) == 0) {
      return 0;
    }
  }
  for (i=0; i < nports; i++) {
    if (strcmp (port_n[i], id) == 0) {
      return 0;
    }
  }

  if (!I->Add (id, t)) {
    return 0;
  }

  nports++;

  if (!port_n) {
    NEW (port_n, const  char *);
  }
  else {
    REALLOC (port_n, const char *, nports);
  }
  if (!port_t) {
    NEW (port_t, InstType *);
  }
  else {
    REALLOC (port_t, InstType *, nports);
  }

  port_n[nports-1] = id;
  port_t[nports-1] = t;

  return 1;
}

int UserDef::FindPort (const char *id)
{
  int i;
  
  for (i=0; i < nt; i++) {
    if (strcmp (pn[i], id) == 0) {
      return -(i+1);
    }
  }
  for (i=0; i < nports; i++) {
    if (strcmp (port_n[i], id) == 0) {
      return (i+1);
    }
  }
  return 0;
}


UserDef::UserDef (ActNamespace *ns)
{
  level = ACT_MODEL_PRS;	/* default */
  parent = NULL;

  defined = 0;
  expanded = 0;
  pending = 0;

  nt = 0;
  n_strict = 0;
  pt = NULL;
  pn = NULL;
  pdefault = NULL;
  exported = 0;

  name = NULL;
  
  nports = 0;
  port_t = NULL;
  port_n = NULL;
  unexpanded = NULL;

  b = NULL;

  lang = new act_languages ();

  I = new Scope(ns->CurScope());
  I->setUserDef (this);
  _ns = ns;

  file = NULL;
  lineno = 0;

  has_refinement = NULL;
  parent_refinement = NULL;

  inherited_templ = 0;
  inherited_param = NULL;

  A_INIT (um);
}

UserDef::~UserDef()
{
  int i;
  if (pt) {
    for (i=0; i < nt; i++) {
      if (pt[i]) {
	delete pt[i];
      }
    }
    FREE (pt);
  }
  if (pdefault) {
    // XXX: what about pdefault[i]?
    FREE (pdefault);
  }
  if (pn) {
    FREE (pn);
  }
  if (port_t) {
    for (i=0; i < nports; i++) {
      if (port_t[i]) {
	delete port_t[i];
      }
    }
    FREE (port_t);
  }
  if (port_n) {
    FREE (port_n);
  }
  if (I) {
    delete I;
  }
  if (b) {
    delete b;
  }

  if (A_LEN (um) > 0) {
    for (int i=0; i < A_LEN (um); i++) {
      Assert (um[i], "NULL macro?");
      delete um[i];
    }
    A_FREE (um);
  }

  if (inherited_param) {
    FREE (inherited_param);
  }

  if (lang) {
    delete lang;
  }
}

void UserDef::MkCopy (UserDef *u)
{
  parent = u->parent; u->parent = NULL;
  defined  = u->defined; u->defined = 0;
  expanded = u->expanded; u->expanded = 0;
  pending = u->pending; u->pending = 0;

  lang = u->lang;
  u->lang = new act_languages ();

  nt = u->nt; u->nt = 0;
  n_strict = u->n_strict; u->n_strict = 0;
  
  pt = u->pt; u->pt = NULL;
  pn = u->pn; u->pn = NULL;
  pdefault = u->pdefault; u->pdefault = NULL;

  exported = u->exported; u->exported = 0;

  nports = u->nports; u->nports = 0;
  port_t = u->port_t; u->port_t = NULL;
  port_n = u->port_n; u->port_n = NULL;

  I = u->I; u->I = NULL;
  I->setUserDef (this);

  name = u->name; u->name = NULL;
  b = u->b; u->b = NULL;
  _ns = u->_ns; u->_ns = NULL;

  unexpanded = u->unexpanded;
  level = u->level;

  file = u->file;
  lineno = u->lineno;
  has_refinement = u->has_refinement;
  parent_refinement = u->parent_refinement;

  inherited_templ = u->inherited_templ;
  inherited_param = u->inherited_param;
  u->inherited_param = NULL;
  u->inherited_templ = 0;

  A_ASSIGN (um, u->um);
  u->um = NULL;

  for (int i=0; i < A_LEN (um); i++) {
    if (um[i]->getFunction()) {
      um[i]->updateFn (this);
    }
  }
}


void UserDef::Clone (UserDef *u)
{
  parent = u->parent;
  defined  = u->defined;
  expanded = u->expanded;
  pending = u->pending;

  lang = u->lang->Clone();

  nt = u->nt;
  n_strict = u->n_strict;
  pt = u->pt;
  pn = u->pn;

  if (nt > 0) {
    MALLOC (pdefault, AExpr *, nt);
    for (int i=0; i < nt; i++) {
      pdefault[i] = u->pdefault[i];
    }
  }
  else {
    pdefault = NULL;
  }

  exported = u->exported;

  nports = u->nports;
  if (nports > 0) {
    MALLOC (port_t, InstType *, nports);
    MALLOC (port_n, const char *, nports);
    for (int i=0; i < nports; i++) {
      port_t[i] = u->port_t[i];
      port_n[i] = string_cache (u->port_n[i]);
    }
  }
  else {
    port_t = NULL;
    port_n = NULL;
  }
  
  I->setUserDef (this);
  name = string_cache (u->name);

  //b = u->b->Clone();
  b = NULL;

  unexpanded = u->unexpanded;
  level = u->level;

  file = string_cache (u->file);
  lineno = u->lineno;
  has_refinement = list_dup (u->has_refinement);
  parent_refinement = list_dup (u->parent_refinement);

  inherited_templ = u->inherited_templ;

  if (inherited_templ > 0) {
    /*--- we have a slot for each template parameter --*/
    MALLOC (inherited_param, inst_param *, nt);
    for (int i=0; i < nt; i++) {
      inherited_param[i] = u->inherited_param[i];
    }
  }
  else {
    inherited_param = NULL;
  }

  if (A_LEN (um) > 0) {
    A_NEWP (um, UserMacro *, A_LEN (u->um));
  }
  else {
    A_INIT (um);
  }

  for (int i=0; i < A_LEN (u->um); i++) {
    um[i] = u->um[i]->Clone (this);
  }
}

Function::Function (UserDef *u) : UserDef (u)
{
  b = NULL;
  ret_type = NULL;
  is_simple_inline = 0;
}

Function::~Function ()
{
  if (b) {
    delete b;
  }
}


Interface::Interface (UserDef *u) : UserDef (u)
{

}

PStruct::PStruct (UserDef *u) : UserDef (u)
{

}

Interface::~Interface() { }

PStruct::~PStruct() { }


void UserDef::SetParent (InstType *t)
{
  UserDef *x;
  parent = t;

  if (!t) return;

  x = dynamic_cast<UserDef *>(t->BaseType());
  if (x && x->getNumParams() > 0) {
    if (x->inherited_templ > 0 || t->getNumParams() > 0) {
      int i = 0;
      inst_param *ip = NULL;
      MALLOC (inherited_param, inst_param *, nt);

      for (int j=0; j < nt; j++) {
	inherited_param[j] = NULL;
      }

      if (x->inherited_templ > 0) {
	i = nt - x->getNumParams();
	for (int j=0; j < x->getNumParams(); j++) {
	  // copy all inherited params set in parent
	  inherited_param[i+j] = x->inherited_param[j];
	  inherited_templ++;
	}
      }
      if (t->getNumParams() > 0) {
	ip = t->allParams ();
	i = nt - x->getNumParams();
	for (int j=0; j < t->getNumParams(); j++) {
	  while (inherited_param[i] && i < nt) {
	    i++;
	  }
	  if (i == nt) {
	    fatal_error ("Too many template parameters specified?");
	  }
	  inherited_param[i++] = &ip[j];
	  inherited_templ++;
	}
      }
    }
  }
}


int UserDef::isStrictPort (const  char *s)
{
  int i;

  /*printf ("mt = %d, nt = %d [%x]\n", mt, nt, this);*/

  for (i=0; i < n_strict; i++) {
    if (strcmp (s, pn[i]) == 0) {
      return 1;
    }
  }
  return 0;
}

int UserDef::isPort (const  char *s)
{
  int i;

  /*printf ("mt = %d, nt = %d [%x]\n", mt, nt, this);*/

  for (i=0; i < nports; i++) {
    if (strcmp (s, port_n[i]) == 0) {
      return 1;
    }
  }
  for (i=0; i < nt; i++) {
    if (strcmp (s, pn[i]) == 0) {
      return 1;
    }
  }
  return 0;
}


Data::Data (UserDef *u) : UserDef (u)
{
  int i;

  is_enum = 0;
  is_eint = 0;
  b = NULL;
  enum_vals = NULL;
  ifaces = NULL;

  for (i=0; i < ACT_NUM_STD_METHODS; i++) {
    methods[i] = NULL;
  }
}

Data::~Data()
{
  if (enum_vals) {
    list_free (enum_vals);
  }
  enum_vals = NULL;
}

Channel::Channel (UserDef *u) : UserDef (u)
{
  int i;

  b = NULL;

  for (i=0; i < ACT_NUM_STD_METHODS; i++) {
    methods[i] = NULL;
  }
  for (i=0; i < ACT_NUM_EXPR_METHODS; i++) {
    emethods[i] = NULL;
  }
}

Channel::~Channel()
{
  
}


/*------------------------------------------------------------------------
 *  Compare two user-defined types
 *------------------------------------------------------------------------*/
int UserDef::isEqual (const UserDef *u) const
{
  int i;

  if (parent != u->parent) {
    if (!parent || !u->parent) return 0;
    if (!parent->isEqual (u->parent)) {
      return 0;
    }
  }
  if (nt != u->nt) return 0;
  if (nports != u->nports) return 0;

  if (exported != u->exported) return 0;
  if (expanded != u->expanded) return 0;

  for (i=0; i < nt; i++) {
    if (pn[i] != u->pn[i]) return 0;
    if (!pt[i]->isEqual (u->pt[i])) return 0;
    if (pdefault[i] && !u->pdefault[i] ||
	!pdefault[i] && u->pdefault[i]) return 0;
    if (pdefault[i]) {
      if (!pdefault[i]->isEqual (u->pdefault[i])) return 0;
    }
  }

  for (i=0; i < nports; i++) {
    if (port_n[i] != u->port_n[i]) return 0;
    if (!port_t[i]->isEqualDir (u->port_t[i])) return 0;
  }
  
  return 1;
}

/*------------------------------------------------------------------------
 *  See if two user-defined types agree on port parameters
 *------------------------------------------------------------------------*/
int UserDef::isMixedArray (const UserDef *u) const
{
  int i;

  if (parent != u->parent) {
    if (!parent || !u->parent) return 0;
    if (!parent->isMixedArray (u->parent)) {
      return 0;
    }
  }

  if (unexpanded != u->unexpanded) return 0;
  // unexpanded type is the same!
  
  if (nt != u->nt) {
    if (nt >= n_strict && u->nt >= n_strict) {
      /* okay */
    }
    else {
      return 0;
    }
  }

  int num_check = nt;
  if (nt < u->nt) {
    num_check = u->nt;
  }
  if (num_check > n_strict) {
    num_check = n_strict;
  }
  
  /* check if the specified template parameters are actually equal */
  for (int i=0; i < num_check; i++) {
    int num;
    ValueIdx *vx1, *vx2;
    vx1 = I->LookupVal (pn[i]);
    vx2 = u->I->LookupVal (pn[i]);

    if (pt[i]->arrayInfo()) {
      num = pt[i]->arrayInfo()->size();
    }
    else {
      num = 1;
    }

    if (TypeFactory::isPIntType (pt[i])) {
      for (int i=0; i < num; i++) {
	if (I->issetPInt (vx1->u.idx + i) !=
	    u->I->issetPInt (vx2->u.idx + i)) {
	  return 0;
	}
	if (I->issetPInt (vx1->u.idx + i) &&
	    (I->getPInt (vx1->u.idx + i) !=
	     u->I->getPInt (vx2->u.idx + i))) {
	  return 0;
	}
      }
    }
    else if (TypeFactory::isPBoolType (pt[i])) {
      for (int i=0; i < num; i++) {
	if (I->issetPBool (vx1->u.idx + i) !=
	    u->I->issetPBool (vx2->u.idx + i)) {
	  return 0;
	}
	if (I->issetPBool (vx1->u.idx + i) &&
	    (I->getPBool (vx1->u.idx + i) !=
	     u->I->getPBool (vx2->u.idx + i))) {
	  return 0;
	}
      }
    }
    else if (TypeFactory::isPRealType (pt[i])) {
      for (int i=0; i < num; i++) {
	if (I->issetPReal (vx1->u.idx + i) !=
	    u->I->issetPReal (vx2->u.idx + i)) {
	  return 0;
	}
	if (I->issetPReal (vx1->u.idx + i) &&
	    (I->getPReal (vx1->u.idx + i) !=
	     u->I->getPReal (vx2->u.idx + i))) {
	  return 0;
	}
      }
    }
    else if (TypeFactory::isPTypeType (pt[i])) {
      for (int i=0; i < num; i++) {
	if (I->issetPType (vx1->u.idx + i) !=
	    u->I->issetPType (vx2->u.idx + i)) {
	  return 0;
	}
	if (I->issetPType (vx1->u.idx + i) &&
	    !(I->getPType (vx1->u.idx + i))->isEqual (u->I->getPType (vx2->u.idx + i))) {
	  return 0;
	}
      }
    }
    else if (TypeFactory::isPStructType (pt[i])) {
      if (!pt[i]->isEqual (u->pt[i])) return 0;
      
      Scope::pstruct s1, s2;
      s1 = I->getPStruct (vx1->u.idx);
      s2 = u->I->getPStruct (vx2->u.idx);

      int pb, pi, pr, npt;

      PStruct *ps = dynamic_cast<PStruct *> (pt[i]->BaseType ());
      Assert (ps, "What?");
      ps->getCounts (&pb, &pi, &pr, &npt);

      for (int i=0; i < num; i++) {
	for (int j=0; j < pi*num; j++) {
	  if (I->issetPInt (s1.i_off + j) !=
	      u->I->issetPInt (s2.i_off + j)) return 0;
	  if (I->issetPInt (s1.i_off + j) &&
	      (I->getPInt (s1.i_off + j) != 
	       u->I->getPInt (s2.i_off + j))) return 0;
	}
	for (int j=0; j < pb*num; j++) {
	  if (I->issetPBool (s1.b_off + j) !=
	      u->I->issetPBool (s2.b_off + j)) return 0;
	  if (I->issetPBool (s1.b_off + j) &&
	      (I->getPBool (s1.b_off + j) != 
	       u->I->getPBool (s2.b_off + j))) return 0;
	}
	for (int j=0; j < pr*num; j++) {
	  if (I->issetPReal (s1.r_off + j) !=
	      u->I->issetPReal (s2.r_off + j)) return 0;
	  if (I->issetPReal (s1.r_off + j) &&
	      (I->getPReal (s1.r_off + j) != 
	       u->I->getPReal (s2.r_off + j))) return 0;
	}
	for (int j=0; j < npt*num; j++) {
	  if (I->issetPType (s1.t_off + j) !=
	      u->I->issetPType (s2.t_off + j)) return 0;
	  if (I->issetPType (s1.t_off + j) &&
	      !(I->getPType (s1.t_off + j))->isEqual (u->I->getPType (s2.t_off + j))) return 0;
	}
      }
    }
    else {
      fatal_error ("Non-parameter type in template? This should have been caught earlier");
    }
  }

  for (i=0; i < nports; i++) {
    if (port_n[i] != u->port_n[i]) return 0;
    if (!port_t[i]->isEqualDir (u->port_t[i])) return 0;
  }
  return 1;
}

int UserDef::isMixedArray (const Type *t) const
{
  const UserDef *u = dynamic_cast<const UserDef *>(t);
  if (!u) return 0;
  if (u == this) return 1;
  return isMixedArray (u);
}


  

static int recursion_depth = 0;

int _act_inc_rec_depth () { recursion_depth++; return recursion_depth; }
void _act_dec_rec_depth() { recursion_depth--; }

/*------------------------------------------------------------------------
 *
 *   Expand user-defined type! 
 *
 *------------------------------------------------------------------------
 */
UserDef *UserDef::Expand (ActNamespace *ns, Scope *s,
			  int spec_nt, inst_param *u,
			  int *cache_hit, int is_proc)
{
  UserDef *ux;
  int k, sz, len;
  InstType *x, *p;  
  Array *xa;

  int recval = _act_inc_rec_depth();

  if (recval >= Act::max_recurse_depth) {
    act_error_ctxt (stderr);
    fatal_error ("Exceeded maximum recursion depth of %d\n", Act::max_recurse_depth);
  }

  /* nt = # of specified parameters
     u = expanded instance paramters
  */
#if 0
  fprintf (stderr, "[In expand userdef] %s [parent: %d]\n", getName(),
	   inherited_templ);
  fprintf (stderr, "  nt=%d, spec_nt=%d  <", nt, spec_nt);
  for (int i=0; i < spec_nt; i++) {
    u[i].u.tp->Print (stderr);
    if (i != spec_nt-1) {
      fprintf (stderr, " , ");
    }
  }
  fprintf (stderr, ">\n");
#endif

  /* create a new userdef type */
  ux = new UserDef (_ns);
  ux->unexpanded = this;
  ux->file = file;
  ux->lineno = lineno;
  ux->has_refinement = has_refinement;
  ux->parent_refinement = parent_refinement;

  if (defined) {
    ux->MkDefined();
  }

  /* set its scope to "expanded" mode */
  ux->I->FlushExpand();
  if (is_proc == 2 || is_proc == 3) {
    ux->I->mkFunction();
  }
  /* set to pending */
  ux->pending = 1;
  ux->expanded = 1;

  InstType *instparent;
  UserDef *uparent;

  instparent = parent;
  if (instparent) {
    uparent = dynamic_cast <UserDef *> (instparent->BaseType());
  }
  else {
    uparent = NULL;
  }

  /* create bindings for type parameters */
  int i;
  int ii = 0;

  for (i=0; i < nt; i++) {
    p = getPortType (-(i+1));
    Assert (p, "What?");
    x = p->Expand (ns, ux->I); // this is the real type of the
                               // parameter

    if (x->arrayInfo() && x->arrayInfo()->size() == 0) {
      // we just skip this one!
      continue;
    }

    if (x->arrayInfo() && x->arrayInfo()->size() == 0) {
      act_error_ctxt (stderr);
      fatal_error ("Template parameter `%s': zero-length array creation not permitted", getPortName (-(i+1)));
    }

    /* add parameter to the scope */
    ux->AddMetaParam (x, pn[i], NULL);
    if (i < n_strict) {
      ux->markStrict ();
    }

    /* this one gets bound to:
       - the next specified parameter, if it exists
       - the next inherited parameter, if it exists
    */
    inst_param *bind_param = NULL;
    inst_param tmp_val;
    if (inherited_templ > 0 && inherited_param[i]) {
      bind_param = inherited_param[i];
    }
    else if (ii < spec_nt) {
      bind_param = &u[ii];
      ii++;
    }
    else {
      if (pdefault[i]) {
	tmp_val.isatype = 0;
	tmp_val.u.tp = pdefault[i]->Expand (ns, ux->I);
	bind_param = &tmp_val;
      }
      else {
	bind_param = NULL;
      }
    }

    if (!bind_param) continue;

    if (TypeFactory::isPTypeType (p->BaseType())) {
      if (!bind_param->isatype) {
	AExpr *rhsval = bind_param->u.tp;
	x = rhsval->isType();
      }
      else {
	x = bind_param->u.tt;
      }
      if (x) {
	x = x->Expand (ns, ux->I);
	ux->I->BindParam (pn[i], x);
      }
      else {
	act_error_ctxt (stderr);
	fprintf (stderr, "   Parameter: ");
	bind_param->u.tp->Print (stderr);
	fprintf (stderr, "\n");
	fatal_error ("Typechecking failed for parameter %d: expected type.", i);
      }
    }
    else  {
      InstType *rhstype;

      if (bind_param->isatype) {
	act_error_ctxt (stderr);
	fprintf (stderr, "   Parameter: ");
	bind_param->u.tt->Print (stderr);
	fprintf (stderr, "\n");
	fatal_error ("Typechecking failed for parameter %d: expected value.", i);
      }

      AExpr *rhsval = bind_param->u.tp;
      if (!rhsval->isArrayExpr()) {
	rhsval = rhsval->Expand (ns, ux->I);
      }
      rhstype = rhsval->getInstType (ux->I, NULL, 1);
      if (type_connectivity_check (x, rhstype) != 1) {
	act_error_ctxt (stderr);
	fprintf (stderr, "Typechecking failed, ");
	x->Print (stderr);
	fprintf (stderr, "  v/s ");
	rhstype->Print (stderr);
	fprintf (stderr, "\n\t%s\n", act_type_errmsg());
	exit (1);
      }
#if 0
      printf ("    <> bind %s := ", pn[i]);
      rhsval->Print (stdout);
      printf ("\n");
#endif	
      ux->I->BindParam (pn[i], rhsval);
      delete rhstype;
      if (!rhsval->isArrayExpr()) {
	delete rhsval;
      }
    }
  }
  ux->n_strict = n_strict;

  int parent_start;
  if (parent && TypeFactory::isUserType (parent)) {
    parent_start = (nt - (dynamic_cast<UserDef *> (parent->BaseType()))->getNumParams());
    if (parent_start >= spec_nt) {
      parent_start = -1;
    }
  }
  else {
    parent_start = -1;
  }
  
  /*
     create a name for it!
     (old name)"<"string-from-types">"

     create a fresh scope

     expand out the body of the type

     insert the new type into the namespace into the xt table
  */

  sz = 0;

  /* type< , , , ... , > + end-of-string */
  /* for arrays, originally we had {a,b,c}... the expanded values.
     instead, we now have scope#idx
  */
  sz = strlen (getName()) + 3 + nt;

  ii=0;

  for (int i=0; i < nt; i++) {
    InstType *x;
    Array *xa;
    ValueIdx *vx;

    if (inherited_templ > 0 && inherited_param[i]) {
      continue;
    }
    if (ii == spec_nt) {
      break;
    }

    x = ux->getPortType (-(i+1));
    vx = ux->I->LookupVal (pn[i]);
    xa = x->arrayInfo();
    if (TypeFactory::isPTypeType (x->BaseType())) {
      if (xa) {
	act_error_ctxt (stderr);
	fatal_error ("ptype array parameters not supported");
      }

      if (ii < spec_nt) {
	if (u[ii].isatype) {
	  x = u[ii].u.tt;
	}
	else {
	  x = u[ii].u.tp->isType();
	  if (!x) {
	    act_error_ctxt (stderr);
	    fprintf (stderr, "Typechecking failed for param #%d ", i);
	    u[ii].u.tp->Print (stderr);
	    fprintf (stderr, "\n");
	    exit (1);
	  }
	}
      }
      else {
	x = NULL;
      }
      /* x is now the value of the parameter */
      if (x) {
	sz += strlen (x->BaseType()->getName()) + 3;
      }
      /* might have directions, upto 2 characters worth, @ for type */
    }
    else {
      int nchars = 32;
      /*-- if this is a defptype, then we need a different bound 
           for the # of characters --*/
      if (TypeFactory::isPStructType (x->BaseType())) {
	PStruct *ps = dynamic_cast<PStruct *> (x->BaseType());
	nchars = MAX(nchars, ps->sPrintCount());
      }
      /* check array info */
      if (vx->init) {
	if (xa) {
	  Assert (xa->isExpanded(), "Array info is not expanded");
	  sz += nchars*xa->size()+2;
	}
	else {
	  sz += nchars;
	}
      }
    }
    ii++;
  }

  char *buf;
  MALLOC (buf, char, sz);
  k = 0;
  buf[k] = '\0';
  snprintf (buf+k, sz, "%s<", getName());
  len = strlen (buf+k);
  k += len;
  sz -= len;

  ii=0;

  for (int i=0; i < nt; i++) {
    ValueIdx *vx;

    if (inherited_templ > 0 && inherited_param[i]) {
      continue;
    }
    if (ii == spec_nt) {
      break;
    }

    if (ii != 0) {
      snprintf (buf+k, sz, ",");
      len = strlen (buf+k); k += len; sz -= len;
    }
    Assert (sz > 0, "Check");
    x = ux->getPortType (-(i+1));
    vx = ux->I->LookupVal (pn[i]);
    xa = x->arrayInfo();
    if (TypeFactory::isPTypeType (x->BaseType())) {
      if (ii < spec_nt) {
	if (u[ii].isatype) {
	  x = u[ii].u.tt;
	}
	else {
	  x = u[ii].u.tp->isType();
	}	  
      }
      else {
	x = NULL;
      }
      if (x) {
	snprintf (buf+k, sz, "@%s%s", x->BaseType()->getName(),
		  Type::dirstring (x->getDir()));
	len = strlen (buf+k); k += len; sz -= len;
      }
    }
    else {
      if (vx->init) {
	if (xa) {
	  Arraystep *as;
	  
	  snprintf (buf+k, sz, "{");
	  k++; sz--;

	  as = xa->stepper();
	  while (!as->isend()) {
	    if (TypeFactory::isPIntType (x->BaseType())) {
	      snprintf (buf+k, sz, "%lu",
			ux->I->getPInt (vx->u.idx + as->index()));
	    }
	    else if (TypeFactory::isPIntsType (x->BaseType())) {
	      snprintf (buf+k, sz, "%ld",
			ux->I->getPInts (vx->u.idx + as->index()));
	    }
	    else if (TypeFactory::isPRealType (x->BaseType())) {
	      snprintf (buf+k, sz, "%g",
			ux->I->getPReal (vx->u.idx + as->index()));
	    }
	    else if (TypeFactory::isPBoolType (x->BaseType())) {
	      snprintf (buf+k, sz, "%c",
			ux->I->getPBool (vx->u.idx + as->index()) ? 't' : 'f');
	    }
	    else if (TypeFactory::isPStructType (x->BaseType())) {
	      PStruct *ps = dynamic_cast<PStruct *> (x->BaseType());
	      Scope::pstruct off = ux->I->getPStruct (vx->u.idx + as->index());
	      Assert (ps, "Hmm");
	      ps->sPrint (buf+k, sz, ux->I, off);
	    }
	    else {
	      fatal_error ("What type is this?");
	    }
	    len = strlen (buf+k); k+= len; sz-= len;
	    as->step();
	    if (!as->isend()) {
	      snprintf (buf+k, sz, ",");
	      k++; sz--;
	    }
	  }
	  delete as;
	  snprintf (buf+k, sz, "}");
	  k++; sz--;
	}
	else {
	  if (TypeFactory::isPIntType (x->BaseType())) {
	    snprintf (buf+k, sz, "%lu", ux->I->getPInt (vx->u.idx));
	  }
	  else if (TypeFactory::isPIntsType (x->BaseType())) {
	    snprintf (buf+k, sz, "%ld", ux->I->getPInts (vx->u.idx));
	  }
	  else if (TypeFactory::isPRealType (x->BaseType())) {
	    snprintf (buf+k, sz, "%g", ux->I->getPReal (vx->u.idx));
	  }
	  else if (TypeFactory::isPBoolType (x->BaseType())) {
	    snprintf (buf+k, sz, "%c", ux->I->getPBool (vx->u.idx) ? 't' : 'f');
	  }
	  else if (TypeFactory::isPStructType (x->BaseType())) {
	    PStruct *ps = dynamic_cast<PStruct *> (x->BaseType());
	    Scope::pstruct off = ux->I->getPStruct (vx->u.idx);
	    Assert (ps, "Hmm");
	    ps->sPrint (buf+k, sz, ux->I, off);
	  }
	  else {
	    fatal_error ("What type is this?");
	  }
	  len = strlen (buf+k); k+= len; sz-= len;
	}
      }
    }
    ii++;
  }
  snprintf (buf+k, sz, ">");
  k++; sz--;

  Assert (sz >= 0, "Hmmmmm");

  /* now we have the string for the type! */
  UserDef *uy;

  uy = _ns->findType (buf);

  if (uy) {
    if (uy->pending) {
      act_error_ctxt (stderr);
      fatal_error ("Recursive construction of type `%s'", buf);
    }
    FREE (buf);
    /* we found one! */
    delete ux;
    _act_dec_rec_depth ();
    *cache_hit = 1;
    return uy;
  }
  *cache_hit = 0;

  Assert (_ns->CreateType (buf, ux), "Huh");
  FREE (buf);

  if (parent) {
    uparent = dynamic_cast <UserDef *> (parent->BaseType());
    if (uparent) {
      if (parent_start != -1) {
	InstType *parent2 = new InstType (parent);
	parent2->appendParams (spec_nt - parent_start, u+parent_start);
	ux->SetParent (parent2->Expand (ns, ux->CurScope()));
	delete parent2;
      }
      else {
	ux->SetParent (parent->Expand (ns, ux->CurScope()));
      }
    }
    else {
      ux->SetParent (parent->Expand (ns, ux->CurScope()));
    }
  }
  if (ux->parent) {
    ux->parent->MkCached ();
  }
  ux->exported = exported;

  /*-- create ports --*/
  for (int i=0; i < nports; i++) {
    InstType *chk;
    chk = getPortType(i)->Expand (ns, ux->I);

    if (chk->arrayInfo() && chk->arrayInfo()->size() == 0) {
      // skip the port!
      continue;
    }

    /*
     * XXX: This really needs to be "if this is a real type rather
     * than part of an interface". Examples of "part of an interface"
     * are interfaces themselves or functions within interfaces.
     */
    if ((is_proc != 2 && is_proc != 3) && TypeFactory::isInterfaceType (chk)) {
      /* this means that this was a ptype... we need to do more work */
      const char *pt = chk->getPTypeID();
      Assert (pt, "PType ID missing!");
      ValueIdx *vx = ux->CurScope()->LookupVal (pt);
      Assert (vx, "PType ID not found?");
      if (!vx->init || !ux->CurScope()->issetPType (vx->u.idx)) {
	act_error_ctxt (stderr);
	fatal_error ("Ptype `%s' used to instantiate `%s' is not set", pt,
		     getPortName (i));
      }

      InstType *x = new InstType (ux->CurScope()->getPType (vx->u.idx));
      x->MkCached ();
      x->setIfaceType (chk);
      if (chk->arrayInfo()) {
	x->MkArray (chk->arrayInfo());
	chk->arrayInfo()->mkArrayType (x);
      }
      Assert (ux->AddPort (x, getPortName (i)), "Should succeed!");
      chk = x;
    }
    else {
      Assert (ux->AddPort (chk, getPortName (i)), "Should succeed; what happened?!");
    }

    if (chk->arrayInfo() && chk->arrayInfo()->size() == 0) {
      act_error_ctxt (stderr);
      fatal_error ("Port `%s': zero-length array creation not permitted",
		   getPortName (i));
    }
    ActId *tmp = new ActId (getPortName (i));
    tmp->Canonical (ux->CurScope());
    delete tmp;
  }

  /*-- XXX: create this, if necessary --*/
  if (dynamic_cast<Channel *>(this)) {
    InstType *x;
    Assert (parent, "Hmm...");
    x = ux->root();

    Chan *ch = dynamic_cast <Chan *>(x->BaseType());
    Assert (ch, "Hmm?!");
    Assert (ch->datatype(), "What?");
    ux->CurScope()->Add ("self", ch->datatype());

    if (ch->acktype()) {
      ux->CurScope()->Add ("selfack", ch->acktype());
    }
  }
  else if (dynamic_cast<Data *>(this)) {
    InstType *x;

    if (TypeFactory::isStructure (this) || TypeFactory::isUserEnum (this)) {
      /* no self for structures */
    }
    else {
      Assert (parent, "Hmm...");
      x = ux->root();
      ux->CurScope()->Add ("self", x);
    }
  }
  else if (dynamic_cast<Function *>(this)) {
    InstType *x = dynamic_cast<Function *>(this)->getRetType();
    x = x->Expand (ns, ux->I);
    ux->CurScope()->Add ("self", x);
  }
  else {
    /* process, no this pointer */
  }

  /*-- expand body --*/

  /* If the body has variants, select the one that matches the type! */
  if (is_proc == 1 && b && dynamic_cast<ActBody_Variants*>(b) != NULL) {
    // find the matching type!
    



  }

  /* handle any refinement overrides! */
  if (ux && (ux->getRefineList() != NULL) &&
      ActNamespace::Act()->getRefSteps() >=
      list_ivalue (list_first (ux->getRefineList()))) {
    // find any refinement overrides that might apply, and apply them!
    Assert (b, "What?");
    ux->_apply_ref_overrides (b, b);
  }

  if (is_proc == 3) {
    ux->CurScope()->updateParent (s);
  }
  
  if (b) {
    b->Expandlist (ns, ux->I);
  }

  ux->pending = 0;

  _act_dec_rec_depth ();

  return ux;
}



Data *Data::Expand (ActNamespace *ns, Scope *s, int nt, inst_param *u)
{
  Data *xd;
  UserDef *ux;
  int cache_hit;
  int i;

  if (isExpanded() && nt == 0) {
    return this;
  }
  
  ux = UserDef::Expand (ns, s, nt, u, &cache_hit);

  if (cache_hit) {
    return dynamic_cast<Data *>(ux);
  }

  xd = new Data (ux);
  delete ux;

  Assert (_ns->EditType (xd->name, xd) == 1, "What?");
  xd->is_enum = is_enum;
  xd->is_eint = is_eint;
  if (xd->is_enum) {
    xd->is_eint = 1;
  }
  
  for (i=0; i < ACT_NUM_STD_METHODS; i++) {
    xd->methods[i] = hse_expand (methods[i], ns, xd->CurScope());
  }
  if (enum_vals) {
    xd->enum_vals = list_dup (enum_vals);
  }

  if (ifaces) {
    listitem_t *li;
    xd->ifaces = list_new ();
    for (li = list_first (ifaces); li; li = list_next (li)) {
      InstType *iface = (InstType *)list_value (li);
      Assert (list_next (li), "What?");
      list_t *lmap = (list_t *)list_value (list_next (li));
      li = list_next (li);
      list_append (xd->ifaces, iface->Expand (ns, xd->I));
      list_append (xd->ifaces, lmap);
    }
  }
  else {
    xd->ifaces = NULL;
  }

  /*-- expand macros --*/

  int recval = _act_inc_rec_depth ();

  if (recval  >= Act::max_recurse_depth) {
    act_error_ctxt (stderr);
    fatal_error ("Exceeded maximum recursion depth of %d\n", Act::max_recurse_depth);
  }
  
  /*-- do this in two phases: first, the built-in ones! --*/
  for (int i=0; i < A_LEN (um); i++) {
    if (um[i]->isBuiltinMacro()) {
      A_NEW (xd->um, UserMacro *);
      act_expr_push_macro_context (xd->um, A_LEN (xd->um));
      A_NEXT (xd->um) = um[i]->Expand (xd, ns, xd->I, 0);
      act_expr_pop_macro_context ();
      A_NEXT (xd->um)->setParent (xd);
      A_NEXT (xd->um)->populateCHP ();
      A_INC (xd->um);
    }
  }
  
  for (int i=0; i < A_LEN (um); i++) {
    if (!um[i]->isBuiltinMacro()) {
      A_NEW (xd->um, UserMacro *);
      act_expr_push_macro_context (xd->um, A_LEN (xd->um));
      A_NEXT (xd->um) = um[i]->Expand (xd, ns, xd->I, 0);
      act_expr_pop_macro_context ();
      A_INC (xd->um);
    }
  }

  const char *ret = xd->validateInterfaces ();
  if (ret) {
    act_error_ctxt (stderr);
    fatal_error ("Inconsistent/missing method\n\t%s", ret);
  }

  _act_dec_rec_depth ();

  return xd;
}


Channel *Channel::Expand (ActNamespace *ns, Scope *s, int nt, inst_param *u)
{
  Channel *xc;
  UserDef *ux;
  int cache_hit;
  int i;

  if (isExpanded() && nt == 0) {
    return this;
  }
  ux = UserDef::Expand (ns, s, nt, u, &cache_hit);

  if (cache_hit) {
    return dynamic_cast<Channel *>(ux);
  }

  xc = new Channel (ux);
  delete ux;

  Assert (_ns->EditType (xc->name, xc) == 1, "What?");

  /*-- expand macros --*/
  for (int i=0; i < A_LEN (um); i++) {
    A_NEW (xc->um, UserMacro *);
    A_NEXT (xc->um) = um[i]->Expand (xc, ns, xc->I, 0);
    A_INC (xc->um);
  }

  for (i=0; i < ACT_NUM_STD_METHODS; i++) {
    xc->methods[i] = hse_expand (methods[i], ns, xc->CurScope());
  }
  for (i=0; i < ACT_NUM_EXPR_METHODS; i++) {
    xc->emethods[i] = expr_expand (emethods[i], ns, xc->CurScope(), 0);
  }

  return xc;
}


Function *Function::Expand (ActNamespace *ns, Scope *s, int nt, inst_param *u)
{
  Function *xd;
  UserDef *ux;
  int cache_hit;

  if (isExpanded() && nt == 0) {
    return this;
  }

  ux = UserDef::Expand (ns, s, nt, u, &cache_hit, 2);
  ux->CurScope()->mkFunction();

  if (cache_hit) {
    return dynamic_cast<Function *>(ux);
  }

  xd = new Function (ux);
  delete ux;

  Assert (_ns->EditType (xd->name, xd) == 1, "What?");

  if (!ret_type->isExpanded()) {
    xd->setRetType (ret_type->Expand (ns, xd->I));
  }
  else {
    xd->setRetType (ret_type);
  }

  xd->chkInline();

  return xd;
}

Function *Function::Expand2 (ActNamespace *ns, Scope *s, int nt, inst_param *u)
{
  Function *xd;
  UserDef *ux;
  int cache_hit;

  if (isExpanded() && nt == 0) {
    return this;
  }

  ux = UserDef::Expand (ns, s, nt, u, &cache_hit, 3);
  ux->CurScope()->mkFunction();

  if (cache_hit) {
    return dynamic_cast<Function *>(ux);
  }

  xd = new Function (ux);
  delete ux;

  Assert (_ns->EditType (xd->name, xd) == 1, "What?");

  if (!ret_type->isExpanded()) {
    xd->setRetType (ret_type->Expand (ns, xd->I));
  }
  else {
    xd->setRetType (ret_type);
  }

  xd->chkInline();

  return xd;
}


Interface *Interface::Expand (ActNamespace *ns, Scope *s, int nt, inst_param *u)
{
  Interface *xd;
  UserDef *ux;
  int cache_hit;

  if (isExpanded() && nt == 0) {
    return this;
  }

  ux = UserDef::Expand (ns, s, nt, u, &cache_hit);

  if (cache_hit) {
    return dynamic_cast<Interface *>(ux);
  }

  xd = new Interface (ux);
  delete ux;

  int recval = _act_inc_rec_depth ();

  if (recval >= Act::max_recurse_depth) {
    act_error_ctxt (stderr);
    fatal_error ("Exceeded maximum recursion depth of %d\n", Act::max_recurse_depth);
  }

  Assert (_ns->EditType (xd->name, xd) == 1, "What?");
  
  /*-- expand macros --*/
  for (int i=0; i < A_LEN (um); i++) {
    A_NEW (xd->um, UserMacro *);
    A_NEXT (xd->um) = um[i]->Expand (xd, ns, xd->I, 1);
    A_INC (xd->um);
  }

  _act_dec_rec_depth ();

  return xd;
}

PType *PType::Expand (ActNamespace *ns, Scope *s, int nt, inst_param *u)
{
  Assert (nt == 1, "What?");

  return TypeFactory::Factory()->NewPType (u[0].u.tt->Expand (ns, s));
}

const char *PType::getName ()
{
  if (!i) {
    return "ptype";
  }
  else if (!name) {
    char buf[10240];
    snprintf (buf, 10240, "ptype(");
    i->sPrint (buf+strlen (buf), 10240-strlen (buf));
    snprintf (buf+strlen(buf), 10240-strlen (buf), ")");
    name = Strdup (buf);
  }
  return name;
}

PStruct *PStruct::Expand (ActNamespace *ns, Scope *s, int _nt, inst_param *u)
{
  if (nt < _nt) {
    act_error_ctxt (stderr);
    fatal_error ("PStruct being expanded; too many parameters (%d v/s %d).", nt, _nt);
  }

  if (isExpanded() && _nt == 0) {
    return this;
  }

  recursion_depth++;

  if (recursion_depth >= Act::max_recurse_depth) {
    act_error_ctxt (stderr);
    fatal_error ("Exceeded maximum recursion depth of %d\n", Act::max_recurse_depth);
  }
  
  // in place expansion
  I->FlushExpand ();
  pending = 1;
  expanded = 1;
  for (int i =0; i < nt; i++) {
    pt[i] = pt[i]->Expand (ns, s);
    pt[i]->MkCached ();
    I->Add (pn[i], pt[i]);
  }

  pending = 0;
  recursion_depth--;
  return this;
}

void PStruct::getCounts (int *pb, int *pi, int *pr, int *ptn)
{
  *pb = 0;
  *pi = 0;
  *pr = 0;
  *ptn = 0;
  if (!isExpanded()) return;
  for (int i=0; i < nt; i++) {
    unsigned int sz = 1;
    if (pt[i]->arrayInfo()) {
      sz = pt[i]->arrayInfo()->size();
    }
    if (TypeFactory::isPBoolType (pt[i])) {
      *pb = *pb + sz;
    }
    else if (TypeFactory::isPIntType (pt[i])) {
      *pi = *pi + sz;
    }
    else if (TypeFactory::isPRealType (pt[i])) {
      *pr = *pr + sz;
    }
    else if (TypeFactory::isPTypeType (pt[i])) {
      *ptn = *ptn + sz;
    }
    else if (TypeFactory::isPStructType (pt[i])) {
      int a, b, c, d;
      PStruct *ps = dynamic_cast<PStruct *> (pt[i]->BaseType());
      Assert (ps, "What?");
      ps->getCounts (&a, &b, &c, &d);
      *pb = *pb + sz * a;
      *pi = *pi + sz * b;
      *pr = *pr + sz * c;
      *ptn = *ptn + sz * d;
    }
    else {
      Assert (0, "New parameterized type?");
    }
  }
}

bool PStruct::getOffset (ActId *v, int *pb, int *pi, int *pr, int *ptn)
{
  *pb = 0;
  *pi = 0;
  *pr = 0;
  *ptn = 0;
  if (!isExpanded()) return false;

  // asking for an offset, but actually this is the entire type!
  if (!v) return true;

  for (int i=0; i < nt; i++) {
    unsigned int sz = 1;
    if (pt[i]->arrayInfo()) {
      sz = pt[i]->arrayInfo()->size();
    }

    if (strcmp (v->getName(), pn[i]) == 0) {
      // match!
      // XXX here:
      if (v->arrayInfo() && !pt[i]->arrayInfo()) {
	return false;
      }
      if (!v->arrayInfo() && pt[i]->arrayInfo() && v->Rest()) {
	return false;
      }
      unsigned int xoff;
      int a, b, c, d;

      if (v->arrayInfo()) {
	Assert (pt[i]->arrayInfo(), "Hmm?");
	xoff = pt[i]->arrayInfo()->Offset (v->arrayInfo());
      }
      else {
	xoff = 0;
      }

      if (TypeFactory::isPBoolType (pt[i])) {
	if (v->Rest()) {
	  return false;
	}
	*pb = *pb + xoff;
	*pi = -1;
	*pr = -1;
	*ptn = -1;
	return true;
      }
      else if (TypeFactory::isPIntType (pt[i])) {
	if (v->Rest()) {
	  return false;
	}
	*pi = *pi + xoff;
	*pb = -1;
	*pr = -1;
	*ptn = -1;
	return true;
      }
      else if (TypeFactory::isPRealType (pt[i])) {
	if (v->Rest()) {
	  return false;
	}
	*pr = *pr + xoff;
	*pb = -1;
	*pi = -1;
	*ptn = -1;
	return true;
      }
      else if (TypeFactory::isPTypeType (pt[i])) {
	if (v->Rest()) {
	  return false;
	}
	*ptn = *ptn + xoff;
	*pb = -1;
	*pi = -1;
	*pr = -1;
	return true;
      }
      else if (TypeFactory::isPStructType (pt[i])) {
	int a, b, c, d;
	PStruct *ps = dynamic_cast<PStruct *> (pt[i]->BaseType());
	Assert (ps, "What?");
	ps->getCounts (&a, &b, &c, &d);
	*pb = *pb + xoff * a;
	*pi = *pi + xoff * b;
	*pr = *pr + xoff * c;
	*ptn = *ptn + xoff * d;
	if (v->Rest()) {
	  if (!ps->getOffset (v->Rest(), &a, &b, &c, &d)) {
	    return false;
	  }
	  *pb += a;
	  *pi += b;
	  *pr += c;
	  *ptn += d;
	}
	return true;
      }
      else {
	Assert (0, "New parameterized type?");
      }
    }
    else {
      if (TypeFactory::isPBoolType (pt[i])) {
	*pb = *pb + sz;
      }
      else if (TypeFactory::isPIntType (pt[i])) {
	*pi = *pi + sz;
      }
      else if (TypeFactory::isPRealType (pt[i])) {
	*pr = *pr + sz;
      }
      else if (TypeFactory::isPTypeType (pt[i])) {
	*ptn = *ptn + sz;
      }
      else if (TypeFactory::isPStructType (pt[i])) {
	int a, b, c, d;
	PStruct *ps = dynamic_cast<PStruct *> (pt[i]->BaseType());
	Assert (ps, "What?");
	ps->getCounts (&a, &b, &c, &d);
	*pb = *pb + sz * a;
	*pi = *pi + sz * b;
	*pr = *pr + sz * c;
	*ptn = *ptn + sz * d;
      }
      else {
	Assert (0, "New parameterized type?");
      }
    }
  }
  return false;
}


Int *Int::Expand (ActNamespace *ns, Scope *s, int nt, inst_param *u)
{
  Int *ix;
  AExpr *ae;
  InstType *it;
  
  Assert (nt == 1, "What?");

  if (u[0].u.tp) {
    ae = u[0].u.tp->Expand (ns, s);
  }
  else {
    ae = new AExpr (const_expr (32));
  }
  it = ae->getInstType (s, NULL);
  if (!TypeFactory::isPIntType (it->BaseType()) ||
      it->arrayInfo()) {
    act_error_ctxt (stderr);
    fprintf (stderr, "Expanding integer type; parameter is not an integer\n");
    fprintf (stderr, " parameter: ");
    ae->Print (stderr);
    fprintf (stderr, "\n");
    exit (1);
  }
  delete it;

  AExprstep *step = ae->stepper();

  ix = TypeFactory::Factory()->NewInt (kind, step->getPInt());

  step->step();
  Assert (step->isend(), "Hmm?");

  delete step;
  delete ae;

  return ix;
}

const char *Int::getName()
{
  const char *k2v;

  if (name) return name;
  
  if (kind == 0) {
    k2v = "int";
  }
  else if (kind == 1) {
    /*-- no longer used --*/
    k2v = "ints";
  }
  else {
    k2v = "enum";
  }
  
  if (w == -1) {
    name = k2v;
  }
  else {
    char buf[1024];
    snprintf (buf, 1024, "%s<%d>", k2v, w);
    name = Strdup (buf);
  }
  return name;
}

const char *Chan::getName ()
{
  char buf[10240];
  if (name) return name;

  if (!p) {
    snprintf (buf, 10240, "chan");
  }
  else {
    snprintf (buf, 10240, "chan(");
    p->sPrint (buf+strlen (buf), 10239-strlen(buf));
    if (ack) {
      strcat (buf, ",");
      ack->sPrint (buf + strlen (buf), 10239 - strlen (buf));
    }
    strcat (buf, ")");
  }
  name = Strdup (buf);
  return name;
}


Chan *Chan::Expand (ActNamespace *ns, Scope *s, int nt, inst_param *u)
{
  Chan *cx;
  InstType *cp, *ack;

  Assert (nt == 1 || nt == 2, "Hmm");
  cp = u[0].u.tt->Expand (ns, s);
  if (TypeFactory::isParamType (cp)) {
    act_error_ctxt (stderr);
    fprintf (stderr, "Parameter to channel type is not a datatype\n");
    fprintf (stderr, " parameter: ");
    cp->Print (stderr);
    fprintf (stderr, "\n");
    exit (1);
  }
  ack = NULL;
  if (nt == 2) {
    ack = u[1].u.tt->Expand (ns, s);
    if (TypeFactory::isParamType (ack)) {
      act_error_ctxt (stderr);
      fprintf (stderr, "Parameter to channel type is not a datatype\n");
      fprintf (stderr, " parameter: ");
      cp->Print (stderr);
      fprintf (stderr, "\n");
      exit (1);
    }
  }
  cx = TypeFactory::Factory()->NewChan (cp, ack);
  if (cx->p != cp) {
    /*-- got a cached version --*/
    delete cp;
    if (ack) {
      delete ack;
    }
  }
  return cx;
}


void UserDef::PrintHeader (FILE *fp, const char *type, bool unmangle)
{
  char buf[10240];
  int n;

  if (exported) {
    fprintf (fp, "export ");
  }
  n = getNumParams();
  if (!expanded && n > 0) {
    fprintf (fp, "template <");
    if (n_strict == 0) { fprintf (fp, " | "); }
    for (int i=0; i < n; i++) {
      InstType *it = getPortType (-(i+1));
      Array *a = it->arrayInfo();
      it->clrArray();
      it->Print (fp);
      fprintf (fp, " %s", getPortName (-(i+1)));
      if (a) {
	a->Print (fp);
      }
      it->MkArray (a);

      AExpr *ae = getDefaultParam (i);
      if (ae) {
	fprintf (fp, " = ");
	ae->Print (fp);
      }

      if (i != n-1) {
        if (i == n_strict-1) {
          fprintf (fp, " | ");
        }
        else {
	  fprintf (fp, "; ");
        }
      }
    }
    fprintf (fp, ">\n");
  }
  fprintf (fp, "%s ", type);
  if (expanded) {
    ActNamespace::Act()->mfprintfproc (fp, this, 1);
    fprintf (fp, " ");
  }
  else {
    /* ok there is a possibility of a name conflict here but lets not
       mangle more stuff */
    fprintf (fp, "%s ", getName());
  }

  int skip_ports = 0;

  if (parent) {
    if (!expanded) {
      fprintf (fp, "<: ");
      parent->Print (fp);
      fprintf (fp, " ");
    }
    else {
      if (!TypeFactory::isUserType (parent)) {
	fprintf (fp, "<: ");
	parent->Print (fp);
	fprintf (fp, " ");
      }
    }
  }

  n = getNumPorts ();
  fprintf (fp, "(");
  if (skip_ports < n) {
    for (int i=skip_ports; i < n; i++) {
      InstType *it = getPortType (i);
      Array *a = it->arrayInfo();
      it->clrArray ();
      if (it->isExpanded() && TypeFactory::isUserType (it)) {
	UserDef *tmpu = dynamic_cast<UserDef *> (it->BaseType());
	ActNamespace *ns;
	char *ns_name = NULL;
	ns = tmpu->getns();
	Assert (ns, "Hmm");
	if (ns && ns != ActNamespace::Global() && ns != getns()) {
	  ns_name = ns->Name();
	}
	if (ns_name) {
	  fprintf (fp, "%s::", ns_name);
	  FREE (ns_name);
	}
	ActNamespace::Act()->mfprintfproc (fp, tmpu, 1);
      }
      else {
	it->Print (fp, 1);
      }
      fprintf (fp, " %s", getPortName (i));
      if (a) {
	a->Print (fp);
      }
      it->MkArray (a);
      if (i != n-1) {
	fprintf (fp, "; ");
      }
    }
  }
  fprintf (fp, ")");
}


/*------------------------------------------------------------------------
 *
 *  Returns first built-in type in the parent type hierarchy.
 *
 *     THIS SHOULD ONLY BE CALLED FOR user-defined channels and data
 *     types. 
 *
 *------------------------------------------------------------------------
 */
InstType *UserDef::root () const
{
  if (!parent) {
    return NULL;
  }
  if (TypeFactory::isUserType (parent)) {
    UserDef *ux = dynamic_cast<UserDef *> (parent->BaseType());
    return ux->root();
  }
  return parent;
}


/*------------------------------------------------------------------------
 *  Printing functions
 *------------------------------------------------------------------------
 */

void Channel::Print (FILE *fp)
{
  PrintHeader (fp, "defchan");
  fprintf (fp, "\n{\n");
  if (!expanded) {
    /* print act bodies */
    ActBody *bi;

    for (bi = b; bi; bi = bi->Next()) {
      bi->Print (fp);
    }
  }
  else {
    CurScope()->Print (fp);
  }

  lang->Print (fp);

  int firstmeth = 1;

#define EMIT_METHOD_HEADER(id)			\
  do {						\
    if (methods[id]) {				\
      if (firstmeth) {				\
	fprintf (fp, "  methods {\n");		\
      }						\
      firstmeth = 0;				\
    }						\
  } while (0)

#define EMIT_METHOD_EXPRHEADER(id)		\
  do {						\
    if (emethods[id-ACT_NUM_STD_METHODS]) {	\
      if (firstmeth) {				\
	fprintf (fp, "  methods {\n");		\
      }						\
      firstmeth = 0;				\
    }						\
  } while (0)

#define EMIT_METHOD(id)						\
  do {								\
    EMIT_METHOD_HEADER(id);					\
    if (methods[id]) {						\
      fprintf (fp, "  %s {\n", act_builtin_method_name[id]);	\
      chp_print (fp, methods[id]);				\
      fprintf (fp, "}\n");					\
    }								\
  } while (0)

#define EMIT_METHODEXPR(id)						\
  do {									\
    EMIT_METHOD_EXPRHEADER(id);						\
    if (emethods[id-ACT_NUM_STD_METHODS]) {				\
      fprintf (fp, "  %s =", act_builtin_method_expr[id-ACT_NUM_STD_METHODS]); \
      print_expr (fp, emethods[id-ACT_NUM_STD_METHODS]);		\
      fprintf (fp, ";\n");						\
    }									\
  } while (0)

  for (int i=0; i < ACT_NUM_STD_METHODS; i++) {
    EMIT_METHOD (i);
  }
  for (int i=0; i < ACT_NUM_EXPR_METHODS; i++) {
    EMIT_METHODEXPR (i + ACT_NUM_STD_METHODS);
  }

  emitMacros (fp, firstmeth);
  
  if (!firstmeth) {
    fprintf (fp, "}\n");
  }
  fprintf (fp, "}\n\n");
}

void Data::Print (FILE *fp)
{
  if (isEnum()) {
    fprintf (fp, "defenum ");
    ActNamespace::Act()->mfprintfproc (fp, this, 1);
    if (!isPureEnum() || expanded) {
      fprintf (fp, " : int");
    }
    fprintf (fp, " {\n");
    for (listitem_t *li = list_first (enum_vals); li; li = list_next (li)) {
      if (li != list_first (enum_vals)) {
	fprintf (fp, ", ");
      }
      else {
	fprintf (fp, "   ");
      }
      fprintf (fp, "%s", (char *) list_value (li));
    }
    fprintf (fp, "\n};\n");
    return;
  }
  
  PrintHeader (fp, "deftype");
  fprintf (fp, "\n{\n");
  if (!expanded) {
    /* print act bodies */
    ActBody *bi;

    for (bi = b; bi; bi = bi->Next()) {
      bi->Print (fp);
    }
  }
  else {
    CurScope()->Print (fp);
  }
  
  lang->Print (fp);

  int firstmeth = 1;

  EMIT_METHOD(ACT_METHOD_SET);
  EMIT_METHOD(ACT_METHOD_GET);

  emitMacros (fp, firstmeth);

  if (!firstmeth) {
    fprintf (fp, " }\n");
  }
  fprintf (fp, "}\n\n");
}

void Function::Print (FILE *fp)
{
  PrintHeader (fp, "function");
  fprintf (fp, " : ");
  if (expanded) {
    if (TypeFactory::isUserType (getRetType())) {
      UserDef *u = dynamic_cast<UserDef *> (getRetType()->BaseType());
      ActNamespace::Act()->mfprintfproc (fp, u, 1);
    }
    else {
      getRetType()->Print (fp);
    }
  }
  else {
    char *ns_name = NULL;
    if (TypeFactory::isUserType (getRetType())) {
      UserDef *u = dynamic_cast<UserDef *> (getRetType()->BaseType());
      ActNamespace *ns = u->getns();
      if (ns && ns != ActNamespace::Global() && ns != getns()) {
	ns_name = ns->Name();
      }
    }
    if (ns_name) {
      fprintf (fp, "%s::", ns_name);
      FREE (ns_name);
    }
    getRetType()->Print (fp);
  }
  fprintf (fp, "\n{\n");
  if (!expanded) {
    /* print act bodies */
    ActBody *bi;

    for (bi = b; bi; bi = bi->Next()) {
      bi->Print (fp);
    }
  }
  else {
    CurScope()->Print (fp);
  }

  /* print language bodies */
  lang->Print (fp);

  
  fprintf (fp, "}\n\n");
}


void UserDef::AppendBody (ActBody *x)
{
  if (b) {
    b->Append (x);
  }
  else {
    b = x;
  }
}


void Data::copyMethods (Data *d)
{
  for (int i=0; i < ACT_NUM_STD_METHODS; i++) {
    methods[i] = d->getMethod ((datatype_methods)i);
  }
}

void Data::fixMethodGlobalParams (ActNamespace *cur, ActNamespace *orig)
{
  for (int i=0; i < ACT_NUM_STD_METHODS; i++) {
    if (methods[i]) {
      chp_fixglobals (methods[i], cur, orig);
    }
  }
}

void Channel::copyMethods (Channel *c)
{
  for (int i=0; i < ACT_NUM_STD_METHODS; i++) {
    methods[i] = c->getMethod ((datatype_methods)i);
  }
  for (int i=0; i < ACT_NUM_EXPR_METHODS; i++) {
    emethods[i] = c->geteMethod ((datatype_methods)(i+ACT_NUM_STD_METHODS));
  }
}

void Channel::fixMethodGlobalParams (ActNamespace *cur, ActNamespace *orig)
{
  for (int i=0; i < ACT_NUM_STD_METHODS; i++) {
    if (methods[i]) {
      chp_fixglobals (methods[i], cur, orig);
    }
  }
  for (int i=0; i < ACT_NUM_EXPR_METHODS; i++) {
    if (emethods[i]) {
      emethods[i] = expr_globalids (emethods[i], cur, orig);
    }
  }
}


act_prs *UserDef::getprs ()
{
  return lang->getprs();
}

act_spec *UserDef::getspec ()
{
  return lang->getspec();
}

int UserDef::isEqual (const Type *t) const
{
  const UserDef *u = dynamic_cast<const UserDef *>(t);
  if (!u) return 0;
  if (u == this) return 1;
  return 0;
}

int Int::isEqual (const Type *t) const
{
  const Int *x = dynamic_cast<const Int *>(t);
  if (!x) return 0;
  if (x->kind == kind && x->w == w) return 1;
  return 0;
}
  
int Chan::isEqual (const Type *t) const
{
  const Chan *x = dynamic_cast<const Chan *>(t);
  if (!x) return 0;
  if (x == this) return 1;
  if (!p && !x->p) return 1;
  if (!p || !x->p) return 0;

  if (p->isExpanded()) {
    if (!p->isEqual (x->p)) return 0;
  }
  else {
    if (!p->isEqual (x->p, 1)) return 0;
  }

  if (!ack && !x->ack) return 1;
  if (!ack || !x->ack) return 0;

  if (ack->isExpanded()) {
    if (!ack->isEqual (x->ack)) return 0;
  }
  else {
    if (!ack->isEqual (x->ack, 1)) return 0;
  }
  return 1;
}

int Data::isEqual (const Type *t) const
{
  const Data *x = dynamic_cast<const Data *>(t);
  if (!x) {
    return 0;
  }
  if (x->isEnum() != isEnum()) {
    return 0;
  }
  if (x->isPureEnum() != isPureEnum()) {
    return 0;
  }
  if (!x->isEnum()) {
    return UserDef::isEqual (t);
  }
  Assert (x->enum_vals, "What?");
  Assert (enum_vals, "What!");
  if (list_length (x->enum_vals) != list_length (enum_vals)) {
    return 0;
  }
  listitem_t *li, *mi;
  li = list_first (enum_vals);
  mi = list_first (x->enum_vals);
  while (li && mi) {
    char *s = (char *) list_value (li);
    char *t = (char *) list_value (mi);
    if (strcmp (s, t) != 0) {
      return 0;
    }
    li = list_next (li);
    mi = list_next (mi);
  }
  return 1;
}

int UserDef::isLeaf ()
{
  ActInstiter i(I);

  for (i = i.begin(); i != i.end(); i++) {
    ValueIdx *vx = (*i);
    if (TypeFactory::isProcessType (vx->t)) {
      return 0;
    }
  }
  return 1;
}

void Data::getStructCount (int *nbools, int *nints)
{
  if (!TypeFactory::isStructure (this) || !isExpanded()) {
    *nbools = -1;
    *nints = -1;
    return;
  }
  *nbools = 0;
  *nints = 0;
  _get_struct_count (nbools, nints);
}

void Data::_get_struct_count (int *nb, int *ni)
{
  for (int i=0; i < getNumPorts(); i++ ) {
    InstType *it = getPortType (i);
    int sz;
    if (it->arrayInfo()) {
      sz = it->arrayInfo()->size();
    }
    else {
      sz = 1;
    }
    if (TypeFactory::isIntType (it)) {
      *ni += sz;
    }
    else if (TypeFactory::isBoolType (it)) {
      *nb += sz;
    }
    else if (TypeFactory::isStructure (it)) {
      int tmpb, tmpi;
      Data *d = dynamic_cast<Data *>(it->BaseType());
      Assert (d, "Hmm");
      d->getStructCount (&tmpb, &tmpi);
      *nb += sz*tmpb;
      *ni += sz*tmpi;
    }
    else {
      Data *d = dynamic_cast<Data *> (it->BaseType());
      Assert (d, "Hmm");
      if (TypeFactory::isIntType (d->root())) {
	*ni += sz;
      }
      else if (TypeFactory::isBoolType (d->root())) {
	*nb += sz;
      }
      else {
	Assert (0, "structure/data invariant violated!");
      }
    }
  }
}

int Data::getStructOffset (ActId *field, int *sz, InstType **rit)
{
  int loc_offset = 0;
  Assert (TypeFactory::isStructure (this), "What?");
  if (!field) return -1;
  
  for (int i=0; i < getNumPorts(); i++) {
    InstType *it = getPortType (i);
    int field_sz = 1;

    /* compute the size of the field in terms of # of values */
    if (TypeFactory::isStructure (it)) {
      Data *xd = dynamic_cast<Data *> (it->BaseType());
      int nb, ni;
      xd->getStructCount (&nb, &ni);
      field_sz = nb + ni;
    }

    if (strcmp (field->getName(), getPortName (i)) == 0) {
      /* a partial match */
      if (!field->Rest()) {
	/* a complete match */
        if (field->arrayInfo()) {
	  /* an array index */
	  Assert (it->arrayInfo(), "What?");
	  loc_offset += it->arrayInfo()->Offset (field->arrayInfo()) * field_sz;
	}
	if (sz) {
	  *sz = field_sz;
	  if (it->arrayInfo() && !field->arrayInfo()) {
	    *sz = *sz * it->arrayInfo()->size();
	  }
	}
	if (rit) {
	  *rit = it;
	}
	return loc_offset;
      }
      else {
	Data *d;
	int x;
	Assert (TypeFactory::isStructure (it), "What?");

	if (field->arrayInfo()) {
	  Assert (it->arrayInfo(), "What?");
	  loc_offset += it->arrayInfo()->Offset (field->arrayInfo()) * field_sz;
	}
	d = dynamic_cast <Data *> (it->BaseType());
	x = d->getStructOffset (field->Rest(), sz, rit);
	if (x == -1) {
	  return -1;
	}
	return loc_offset + x;
      }
    }

    if (it->arrayInfo()) {
      loc_offset += field_sz * it->arrayInfo()->size();
    }
    else {
      loc_offset += field_sz;
    }
  }
  return -1;
}

/*
  Flat access of types
*/
Type *Data::getStructType (int offset)
{
  Assert (TypeFactory::isStructure (this), "What?");
  
  for (int i=0; i < getNumPorts(); i++) {
    InstType *it = getPortType (i);
    int field_sz = 1;
    int num;

    if (it->arrayInfo()) {
      num = it->arrayInfo()->size();
    }
    else {
      num = 1;
    }
    
    /* compute the size of the field in terms of # of values */
    if (TypeFactory::isStructure (it)) {
      Data *xd = dynamic_cast<Data *> (it->BaseType());
      int nb, ni;
      xd->getStructCount (&nb, &ni);
      field_sz = nb + ni;

      if (offset < num*field_sz) {
	offset = offset % field_sz;
	return xd->getStructType (offset);
      }
    }
    else {
      if (offset < num) {
	return it->BaseType();
      }
    }
    offset -= num*field_sz;
  }
  return NULL;
}


ActId **Data::getStructFields (int **types)
{
  Assert (TypeFactory::isStructure (this), "What?");
  int nb, ni;
  getStructCount (&nb, &ni);

  ActId **ret;
  int idx;
  MALLOC (ret, ActId *, nb + ni);
  MALLOC (*types, int, nb + ni);

  idx = 0;

  _get_struct_fields (ret, *types, &idx, NULL);
  Assert (idx == nb + ni, "What?");

  return ret;
}

void Data::_get_struct_fields (ActId **a, int *types, int *pos, ActId *prefix)
{
  Assert (TypeFactory::isStructure (this), "What?!");

  for (int i=0; i < getNumPorts(); i++) {
    InstType *it = getPortType (i);
    Array *arr;
    Arraystep *as = NULL;

    if (it->arrayInfo()) {
      as = it->arrayInfo()->stepper();
    }

    while (!as || !as->isend()) {
      if (!as) {
	arr = NULL;
      }
      else {
	arr = as->toArray();
      }
      if (TypeFactory::isStructure (it)) {
	Data *d = dynamic_cast<Data *> (it->BaseType());
	ActId *tmp = new ActId (getPortName (i), arr);
	if (prefix) {
	  ActId *tl;
	  tl = prefix->Tail();
	  tl->Append (tmp);
	  d->_get_struct_fields (a, types, pos, prefix);
	  tl->prune();
	}
	else {
	  d->_get_struct_fields (a, types, pos, tmp);
	}
	delete tmp;
      }
      else {
	ActId *tmp = new ActId (getPortName (i), arr);
	if (prefix) {
	  a[*pos] = prefix->Clone();
	  a[*pos]->Tail()->Append (tmp);
	}
	else {
	  a[*pos] = tmp;
	}
	if (TypeFactory::isBoolType (getPortType (i))) {
	  types[*pos] = 0;
	}
	else {
	  Assert (TypeFactory::isBaseIntType (getPortType (i)), "Structure invariant violated?");
	  types[*pos] = 1;
	}
	*pos = *pos + 1;
      }
      if (as) {
	as->step();
      }
      else {
	break;
      }
    }
  }
}


int Data::getStructOffsetPair (ActId *field, int *boff, int *ioff)
{
  int i_offset = 0;
  int b_offset = 0;
  Assert (TypeFactory::isStructure (this), "What?");
  if (!field) return 0;
  
  for (int i=0; i < getNumPorts(); i++) {
    InstType *it = getPortType (i);
    int field_sz_b, field_sz_i;
    int cnt;

    /* compute the size of the field in terms of # of values */
    if (TypeFactory::isStructure (it)) {
      Data *xd = dynamic_cast<Data *> (it->BaseType());
      xd->getStructCount (&field_sz_b, &field_sz_i);
    }
    else if (TypeFactory::isBaseBoolType (it)) {
      field_sz_b = 1;
      field_sz_i = 0;
    }
    else {
      field_sz_i = 1;
      field_sz_b = 0;
    }

    if (strcmp (field->getName(), getPortName (i)) == 0) {
      /* a partial match */
      if (!field->Rest()) {
	/* a complete match */
        if (field->arrayInfo()) {
	  /* an array index */
	  Assert (it->arrayInfo(), "What?");
	  cnt = it->arrayInfo()->Offset (field->arrayInfo());
	}
	else {
	  cnt = 0;
	}
	i_offset += cnt  * field_sz_i;
	b_offset += cnt * field_sz_b;
	*boff = b_offset;
	*ioff = i_offset;
	return 1;
      }
      else {
	Data *d;
	int x;
	Assert (TypeFactory::isStructure (it), "What?");

	if (field->arrayInfo()) {
	  Assert (it->arrayInfo(), "What?");
	  cnt = it->arrayInfo()->Offset (field->arrayInfo());
	  i_offset += cnt * field_sz_i;
	  b_offset += cnt * field_sz_b;
	}
	d = dynamic_cast <Data *> (it->BaseType());
	x = d->getStructOffsetPair (field->Rest(), boff, ioff);
	if (x == 0) {
	  return 0;
	}
	*boff += b_offset;
	*ioff += i_offset;
	return 1;
      }
    }
    if (it->arrayInfo()) {
      cnt = it->arrayInfo()->size();
    }
    else {
      cnt = 1;
    }
    i_offset += cnt * field_sz_i;
    b_offset += cnt * field_sz_b;
  }
  return 0;
}


int Function::isExternal ()
{
  return !getlang() || !getlang()->getchp();
}

/*
 *  return 1 for input, 2 for output
 */
int Channel::chanDir (ActId *id, int isinput)
{
  int iosend = 0, iorecv = 0;

  InstType *it = I->Lookup (id->getName());

  Assert (it, "Fragmented piece not in the port list?");
  
  int dir = it->getDir ();
  if (dir == Type::INOUT) {
    if (isinput) {
      return 1;
    }
    else {
      return 2;
    }
  }
  else if (dir == Type::OUTIN) {
    if (isinput) {
      return 2;
    }
    else {
      return 1;
    }
  }
  else if (dir == Type::IN) {
    if (isinput) {
      return 3;
    }
    else {
      return 0;
    }
  }
  else if (dir == Type::OUT) {
    if (isinput) {
      return 0;
    }
    else {
      return 3;
    }
  }

  /*-- now look through methods --*/
  if (methods[ACT_METHOD_SET]) {
    iosend = act_hse_direction (methods[ACT_METHOD_SET], id);
  }
  if (!iosend && methods[ACT_METHOD_SEND_REST]) {
    iosend = act_hse_direction (methods[ACT_METHOD_SEND_REST], id);
  }

  dir = 0;

  if (isinput) {
    if (iosend & 1) {
      dir |= 2;
    }
  }
  else {
    if (iosend & 2) {
      dir |= 2;
    }
  }
  
  if (methods[ACT_METHOD_GET]) {
    iorecv = act_hse_direction (methods[ACT_METHOD_GET], id);
  }
  if (!iorecv && methods[ACT_METHOD_RECV_REST]) {
    iorecv = act_hse_direction (methods[ACT_METHOD_RECV_REST], id);
  }

  if (isinput) {
    if (iorecv & 1) {
      dir |= 1;
    }
  }
  else {
    if (iorecv & 2) {
      dir |= 1;
    }
  }
  
  return dir;
}


int Channel::mustbeActiveSend ()
{
  if (geteMethod (ACT_METHOD_SEND_PROBE) &&
      geteMethod (ACT_METHOD_RECV_PROBE)) {
    fprintf (stderr, "Channel type: %s", getName());
    fatal_error ("Channel cannot define probes on both send and receive");
  }
  if (isBiDirectional()) {
    if (geteMethod (ACT_METHOD_SEND_PROBE)) {
      fprintf (stderr, "Channel type: %s", getName());
      fatal_error ("Bidirectional channel cannot define probe on send");
    }
    return 1;
  }
  if (geteMethod (ACT_METHOD_SEND_PROBE)) {
    return 0;
  }
  else if (geteMethod (ACT_METHOD_RECV_PROBE)) {
    return 1;
  }
  else {
    return -1;
  }
}

int Channel::mustbeActiveRecv ()
{
  int x = mustbeActiveSend();
  if (x == 0) {
    return 1;
  }
  else if (x == 1) {
    return 0;
  }
  else {
    return -1;
  }
}


void UserDef::emitMacros (FILE *fp, int &firstmeth)
{
  if (A_LEN (um) > 0) {
    for (int i=0; i < A_LEN (um); i++) {
      UserMacro *u = um[i];
      Assert (u, "Hmm");

      /* don't print built-in macros! */
      if (u->isBuiltinMacro()) {
	continue;
      }

      if (firstmeth) {
	fprintf (fp, "  methods {\n");
	firstmeth = 0;
      }
      u->Print (fp);
      fprintf (fp, "\n");
    }
  }
}

/*--- macros ---*/


UserMacro *UserDef::newMacro (const char *name)
{
  name = string_cache (name);
  for (int i=0; i < A_LEN (um); i++) {
    if (strcmp (um[i]->getName(), name) == 0) {
      return NULL;
    }
  }
  A_NEW (um, UserMacro *);
  A_NEXT (um) = new UserMacro (this, name);
  A_INC (um);
  return um[A_LEN(um)-1];
}

UserMacro *UserDef::newMacro (UserMacro *_um)
{
  A_NEW (um, UserMacro *);
  A_NEXT (um) = _um->Clone (this);
  A_INC (um);
  return um[A_LEN(um)-1];
}

UserMacro *UserDef::getMacro (const char *name)
{
  name = string_cache (name);
  for (int i=0; i < A_LEN (um); i++) {
    if (strcmp (um[i]->getName(), name) == 0) {
      return um[i];
    }
  }
  return NULL;
}


/* copy over userdef */
UserDef::UserDef (UserDef *x)
{
  A_INIT (um);
  MkCopy (x);
}


UserDef *UserDef::getUnexpanded()
{
  return unexpanded;
}

void Data::synthStructMacro ()
{
  UserDef *orig = getUnexpanded();
  UserMacro *tmp_um;

  /* If this is a templated type, the macro may have already been
     created in the unexpanded type. Check if it exists. */
  tmp_um = orig->getMacro (orig->getName());
  if (!tmp_um) {
    /* create it if it doesn't exist */
    tmp_um = orig->newMacro (orig->getName());
  }
  tmp_um->mkBuiltin ();
  tmp_um->setRetType (new InstType (orig->CurScope(), orig, 0));

  /* create it in the expanded type */
  newMacro (orig->getName());
  
  Assert (um[A_LEN (um)-1]->getName() == tmp_um->getName(), "What?");
  
  um[A_LEN(um)-1] = tmp_um->Expand (this, getns(), CurScope(), 0);
  um[A_LEN(um)-1]->setParent (this);
  um[A_LEN(um)-1]->populateCHP ();
  um[A_LEN(um)-1]->updateFn (this);
}



void UserDef::_apply_ref_overrides (ActBody *b, ActBody *srch)
{
  list_t *ol = NULL;

  while (srch) {
    ActBody_Lang *l = dynamic_cast<ActBody_Lang *> (srch);
    if (l) {
      if (l->gettype() == ActBody_Lang::LANG_REFINE) {
	act_refine *r = (act_refine *) l->getlang();
	if (acceptRefine (ActNamespace::Act()->getRefSteps(), r->nsteps)) {
          listitem_t *oi, *oprev;
          if (!ol) {
	    ol = list_new ();
          }

	  /* insert the override into a sorted list of refinement levels */
          oi = list_first (ol);
          oprev = NULL;
          while (oi) {
	    act_refine *rl = (act_refine *) list_value (oi);
	    if (r->nsteps < rl->nsteps) {
	      if (!oprev) {
                list_append_head (ol, r);
                break;
	      }
	      else {
		listitem_t *xtl = list_tail (ol);
		list_append (ol, r);
		list_tail (ol)->next = oi;
		oprev->next = list_tail (ol);
		list_tail (ol) = xtl;
		xtl->next = NULL;
		break;
	      }
	    }
	    oprev = oi;
	    oi = list_next (oi);
          }
          if (!oi) {
             list_append (ol, r);
          }
	}
      }
    }
    srch = srch->Next();
  }
  /* apply overrides in refinement order */
  if (ol) {
    for (listitem_t *oi = list_first (ol); oi; oi = list_next (oi)) {
      act_refine *ri = (act_refine *) list_value (oi);
      refine_override *rl = ri->overrides;

      while (rl) {
	b->updateInstType (rl->ids, rl->it, false, rl->mixed_override);
	rl = rl->next;
      }

      /* also propagate the refinement to the bodies of the earlier
	 refinement bodies! */

      /** XXX: this doesn't correctly handle nested refinement blocks **/
      if (ri->overrides) {
	for (listitem_t *op = list_first (ol); op != oi; op = list_next (op)) {
	  act_refine *rp = (act_refine *) list_value (op);
	  rl = ri->overrides;
	  Assert (rp->nsteps <= ActNamespace::Act()->getRefSteps(), "What?");
	  ActNamespace::Act()->decRefSteps (rp->nsteps);
	  while (rl) {
	    rp->b->updateInstType (rl->ids, rl->it, true, rl->mixed_override);
	    rl = rl->next;
	  }
	  ActNamespace::Act()->incRefSteps (rp->nsteps);
	}
      }
    }
  }
}

Interface::Interface(ActNamespace *ns) : UserDef (ns)
{

}

PStruct::PStruct (ActNamespace *ns) : UserDef (ns)
{

}


void PStruct::sPrint (char *buf, int sz, Scope *sc, Scope::pstruct &off)
{
  int l, k;
  if (!isExpanded()) return;

  k = 0;
#define PRINT_STEP                              \
  do {                                          \
    l = strlen (buf+k);                         \
    k += l;                                     \
    sz -= l;                                    \
    if (sz <= 1) return;                        \
  } while (0)

  snprintf (buf+k,sz,"%s(", getName());
  PRINT_STEP;

  for (int i=0; i < nt; i++) {
    unsigned int arr = 1;
    if (pt[i]->arrayInfo()) {
      arr = pt[i]->arrayInfo()->size();
      snprintf (buf+k,sz, "{");
      PRINT_STEP;
    }
    if (TypeFactory::isPBoolType (pt[i])) {
      for (int cnt=0; cnt < arr; cnt++) {
	snprintf (buf+k,sz, "%s", sc->getPBool (off.b_off) ? "t" : "f");
	PRINT_STEP;
	if (cnt != arr-1) {
	  snprintf (buf+k,sz, ",");
	  PRINT_STEP;
	}
	off.b_off++;
      }
    }
    else if (TypeFactory::isPIntType (pt[i])) {
      for (int cnt=0; cnt < arr; cnt++) {
	snprintf (buf+k, sz, "%lu", sc->getPInt (off.i_off));
	PRINT_STEP;
	if (cnt != arr-1) {
	  snprintf (buf+k,sz, ",");
	  PRINT_STEP;
	}
	off.i_off++;
      }
    }
    else if (TypeFactory::isPRealType (pt[i])) {
      for (int cnt=0; cnt < arr; cnt++) {
	snprintf (buf+k,sz, "%g", sc->getPReal (off.r_off));
	PRINT_STEP;
	if (cnt != arr-1) {
	  snprintf (buf+k,sz, ",");
	  PRINT_STEP;
	}
	off.r_off++;
      }
    }
    else if (TypeFactory::isPTypeType (pt[i])) {
      for (int cnt=0; cnt < arr; cnt++) {
	char lbuf[1024];
	InstType *it = sc->getPType (off.t_off);
	it->sPrint (lbuf, 1024);
	snprintf (buf+k,sz, "%s", lbuf);
	PRINT_STEP;
	if (cnt != arr-1) {
	  snprintf (buf+k,sz, ",");
	  PRINT_STEP;
	}
	off.t_off++;
      }
    }
    else if (TypeFactory::isPStructType (pt[i])) {
      PStruct *ps = dynamic_cast<PStruct *> (pt[i]->BaseType());
      Assert (ps, "What?");

      for (int cnt=0; cnt < arr; cnt++) {
	ps->sPrint (buf+k, sz, sc, off);
	if (cnt != arr-1) {
	  snprintf (buf+k, sz, ",");
	  PRINT_STEP;
	}
      }
    }
    else {
      Assert (0, "New parameterized type?");
    }
    if (pt[i]->arrayInfo()) {
      snprintf (buf+k, sz, "}");
      PRINT_STEP;
    }
    if (i != nt-1) {
      snprintf (buf+k, sz, ",");
      PRINT_STEP;
    }
  }
  snprintf (buf+k,sz,")");
  PRINT_STEP;
}

int PStruct::sPrintCount ()
{
  int l;
  if (!isExpanded()) return 0;

  l = 0;

  // name + "(" + ")" + (nt-1) * ","
  l += 2 + strlen (getName()) + nt;

  for (int i=0; i < nt; i++) {
    unsigned int arr = 1;
    if (pt[i]->arrayInfo()) {
      arr = pt[i]->arrayInfo()->size();

      // "{", "}", "," * size-1
      l += 2 + arr-1;
    }
    if (TypeFactory::isPBoolType (pt[i])) {
      l += arr;
    }
    else if (TypeFactory::isPIntType (pt[i])) {
      l += 32*arr;
    }
    else if (TypeFactory::isPRealType (pt[i])) {
      l += 32*arr;
    }
    else if (TypeFactory::isPTypeType (pt[i])) {
      l += arr*(3 + /* HACK */ 1024);
      // we need to know the type that was passed in here to get its size...
    }
    else if (TypeFactory::isPStructType (pt[i])) {
      PStruct *ps = dynamic_cast<PStruct *> (pt[i]->BaseType());
      Assert (ps, "What?");
      l += arr*ps->sPrintCount();
    }
    else {
      Assert (0, "New parameterized type?");
    }
  }
  return l;
}


Interface *Interface::Clone (ActNamespace *root, ActNamespace *cur)
{
  Interface *x = new Interface (cur);
  x->UserDef::Clone (this);
  return x;
}

Process::Process (ActNamespace *ns) : UserDef (ns)
{
  is_cell = 0;
  ifaces = NULL;
  used_globals = NULL;
  bufcnt = 0;
  force_used_ports = NULL;
}

Process *Process::Clone (ActNamespace *root, ActNamespace *cur)
{
  Process *p = new Process (cur);
  p->UserDef::Clone (this);
  p->is_cell = is_cell;
  p->bufcnt = bufcnt;

  // XXX: fix this
  p->ifaces = list_dup (ifaces);
  p->used_globals = list_dup (used_globals);
  
  return p;
}

Function::Function (ActNamespace *ns) : UserDef (ns)
{
  ret_type = NULL;
  is_simple_inline = 1;
}

Function *Function::Clone (ActNamespace *root, ActNamespace *cur)
{
  Function *f = new Function (cur);
  
  f->ret_type = ret_type;
  f->is_simple_inline = is_simple_inline;
  return f;
}

Channel::Channel (ActNamespace *ns) : UserDef (ns)
{
  for (int i=0; i < ACT_NUM_STD_METHODS; i++) {
    methods[i] = NULL;
  }
  for (int i=0; i < ACT_NUM_EXPR_METHODS; i++) {
    emethods[i] = NULL;
  }
}

Channel *Channel::Clone (ActNamespace *root, ActNamespace *cur)
{
  Channel *c = new Channel (cur);
  c->copyMethods (this);
  return c;
}

Data::Data (ActNamespace *ns) : UserDef (ns)
{
  is_enum = 0;
  is_eint = 0;
  for (int i=0; i < ACT_NUM_STD_METHODS; i++) {
    methods[i] = NULL;
  }
  enum_vals = NULL;
}

Data *Data::Clone (ActNamespace *root, ActNamespace *cur)
{
  Data *d = new Data (cur);
  d->is_enum = is_enum;
  d->is_eint = is_eint;
  d->copyMethods (this);
  d->enum_vals = list_dup (enum_vals);
  return d;
}

InstType *_act_clone_replace (ActNamespace *replace, ActNamespace *newns,
			      InstType *orig);


void UserDef::sharedUpdateClonedTypes (ActNamespace *root,
				       ActNamespace *newroot,
				       UserDef *orig)
{
  for (int i=0; i < nports; i++) {
    port_t[i] = _act_clone_replace (root, newroot, port_t[i]);
  }
  if (orig->b) {
    b = orig->b->Clone (root, newroot);
  }
  if (parent) {
    parent = _act_clone_replace (root, newroot, parent);
  }

  // XXX: default parameter pdefault fixes
  // XXX: language clone fixes (lang)
  // XXX: fix expressions in inherited templ
  // XXX: fix macros
}

void Interface::updateClonedTypes (ActNamespace *root,
				   ActNamespace *newroot,
				   UserDef *u)
{
  UserDef::sharedUpdateClonedTypes  (root, newroot, u);
}


void Process::updateClonedTypes  (ActNamespace *root,
				   ActNamespace *newroot,
				   UserDef *u)
{
  UserDef::sharedUpdateClonedTypes  (root, newroot, u);
  // ifaces
  // globals
}


void Function::updateClonedTypes  (ActNamespace *root,
				   ActNamespace *newroot,
				   UserDef *u)
{
  UserDef::sharedUpdateClonedTypes  (root, newroot, u);
  if (ret_type) {
    ret_type = _act_clone_replace (root, newroot, ret_type);
  }
}

void Channel::updateClonedTypes (ActNamespace *root,
				 ActNamespace *newroot,
				 UserDef *u)
{
  UserDef::sharedUpdateClonedTypes  (root, newroot, u);
  // methods
}

void Data::updateClonedTypes  (ActNamespace *root,
			       ActNamespace *newroot,
			       UserDef *u)
{
  UserDef::sharedUpdateClonedTypes  (root, newroot, u);
  // methods
}


UserDef *UserDef::Clone (ActNamespace */*root*/, ActNamespace */*cur*/)
{
  Assert (0, "This should not be called!");
  return NULL;
}

void UserDef::updateClonedTypes (ActNamespace */*root*/,
				 ActNamespace */*newroot*/,
				 UserDef */*orig*/)
{
  Assert (0, "This should not be called!");
}


void Data::addIface (InstType *iface, list_t *lmap)
{
  if (!ifaces) {
    ifaces = list_new ();
  }
  if (hasIface (iface, 1)) {
    for (listitem_t *li = list_first (ifaces); li; li = list_next (li)) {
      InstType *itmp = (InstType *) list_value (li);
      if (itmp->isEqual (iface, 1)) {
	list_value (li) = iface;
	li = list_next (li);
	Assert (li, "What?");
	list_value (li) = lmap;
	return;
      }
    }
    Assert (0, "Should not be here!");
  }
  list_append (ifaces, iface);
  list_append (ifaces, lmap);
}

int Data::hasIface (InstType *x, int weak)
{
  listitem_t *li;
  if (!ifaces) return 0;
  for (li = list_first (ifaces); li; li = list_next (li)) {
    InstType *itmp = (InstType *)list_value (li);
    Assert (itmp, "What?");
    Interface *tmp = dynamic_cast <Interface *>(itmp->BaseType());
    Assert (tmp, "What?");
    if (itmp->isEqual (x, weak)) {
      return 1;
    }
    li = list_next (li);
  }
  return 0;
}

list_t *Data::findMap (InstType *x)
{
  listitem_t *li;

  if (!ifaces) return NULL;

  Array *xtmp = x->arrayInfo();
  x->clrArray();

  for (li = list_first (ifaces); li; li = list_next (li)) {
    InstType *itmp = (InstType *)list_value (li);
    Assert (itmp, "What?");
    Interface *tmp = dynamic_cast <Interface *>(itmp->BaseType());
    Assert (tmp, "What?");

    if (itmp->isEqual (x)) {
      x->MkArray (xtmp);
      return (list_t *)list_value (list_next (li));
    }
    li = list_next (li);
  }
  x->MkArray (xtmp);
  return NULL;
}

const char *Data::validateInterfaces ()
{
  if (!ifaces) return NULL;
  listitem_t *li;
  for (li = list_first (ifaces); li; li = list_next (li)) {
    InstType *x = (InstType *) list_value (li);
    Interface *ix = dynamic_cast<Interface *> (x->BaseType());
    Assert (ix, "What?!");

    // now typecheck macros
    const char *ret = ix->validateMacros (this, um, A_LEN (um));
    if (ret) {
      return ret;
    }

    li = list_next (li);
  }
  return NULL;
}

void Interface::Print (FILE *fp)
{
  PrintHeader (fp, "interface");
  if (A_LEN (um) > 0) {
    fprintf (fp, "\n{ methods {\n");
    for (int i=0; i < A_LEN (um); i++) {
      um[i]->Print (fp, true);
    }
    fprintf (fp, "  }\n}\n");
  }
  else {
    fprintf (fp, ";\n");
  }
}

const char *Interface::validateMacros (UserDef *u, UserMacro **macros, int count)
{
  static char buf[1024];
  int len;
  // we have to try type substitutions for the interface name with the
  // specified type name!
  for (int i=0; i < A_LEN (um); i++) {
    int idx;
    int err;
    for (idx=0; idx < count; idx++) {
      if (strcmp (macros[idx]->getName(), um[i]->getName()) == 0) {
	break;
      }
    }

    if (idx == count) {
      snprintf (buf, 1024, "Method `%s' from interface '%s' is missing.",
		um[i]->getName(), getName());
      return buf;
    }
    
    /* now check that um[i] and macros[idx] match up! */
    if (um[i]->getNumPorts() != macros[idx]->getNumPorts()) {
      snprintf (buf, 1024, "Method `%s', interface `%s': mismatch in port count (%d vs %d)",
		um[i]->getName (), getName(),
		um[i]->getNumPorts(), macros[idx]->getNumPorts());
      return buf;
    }


    /* match the types for each of the arguments as well as the return value */
    err = 0;
    for (int j=0; j < um[i]->getNumPorts(); j++) {
      /* 1. normal test for typechecking connections, and
	 2. stricter check: the interface must be the same as the type
      */
#define _TYPEMATCH(t1,t2)						\
      do {								\
	if (TypeFactory::isInterfaceType (t1)) {			\
	  InstType *tmp = new InstType (u->CurScope(), u);		\
	  if (!type_connectivity_check ((t2), tmp) ||			\
	      (!u->isEqual ((t2)->BaseType()))) {			\
	    delete tmp;							\
	    err = 1;							\
	  }								\
	  delete tmp;							\
	}								\
	else {								\
	  if (!type_connectivity_check (t1, t2)) {			\
	    err = 1;							\
	  }								\
	}								\
      } while (0)
      _TYPEMATCH(um[i]->getPortType (j), macros[idx]->getPortType (j));
      if (err) {
	snprintf (buf, 1024, "Method `%s', interface `%s': arg #%d type mismatch",
		  um[i]->getName (), getName(), j);
	return buf;
      }
    }

    if (um[i]->getRetType()) {
      if (!macros[idx]->getRetType()) {
	snprintf (buf, 1024, "Method `%s', interface `%s': macro/function inconsistency",
		  um[i]->getName(), getName());
	return buf;
      }
      _TYPEMATCH (um[i]->getRetType(), macros[idx]->getRetType());
      if (err) {
	snprintf (buf, 1024, "Method `%s', interface `%s': return type mismatch",
		  um[i]->getName (), getName());
	return buf;
      }
    }
    else {
      if (macros[idx]->getRetType()) {
	snprintf (buf, 1024, "Method `%s', interface `%s': macro/function inconsistency",
		  um[i]->getName(), getName());
	return buf;
      }
    }
#undef _TYPEMATCH    
  }
  return NULL;
}
