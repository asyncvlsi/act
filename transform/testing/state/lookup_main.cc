/* A global used only in a child PRS has no local declaration in top. */
#include <act/act.h>
#include <act/passes.h>
#include <act/passes/statepass.h>

static int offset (ActStatePass *state, const char *name)
{
  ActId *id = ActId::parseId (name);
  if (!id || !state->checkIdExists (id)) {
    fatal_error ("Missing state for %s", name);
  }
  int result = state->globalBoolOffset (id);
  delete id;
  return result;
}

int main (int argc, char **argv)
{
  Act::Init (&argc, &argv);
  if (argc != 2) {
    fatal_error ("Usage: %s lookup.act", argv[0]);
  }
  Act *act = new Act (argv[1]);
  act->Expand ();
  Process *top = act->findProcess ("top<>", true);
  ActStatePass *state = new ActStatePass (act);
  if (!top || !state->run (top)) {
    fatal_error ("Could not run state pass on top");
  }
  if (offset (state, "Reset") != offset (state, "reset_alias")) {
    fatal_error ("Global and its local alias have different offsets");
  }
  if (offset (state, "a") != offset (state, "u.a") ||
      offset (state, "y") != offset (state, "u.y")) {
    fatal_error ("Port and its child connection have different offsets");
  }
  ActId *unused = ActId::parseId ("Unused");
  if (!unused || state->checkIdExists (unused)) {
    fatal_error ("Unused global should have no state");
  }
  delete unused;
  return 0;
}
