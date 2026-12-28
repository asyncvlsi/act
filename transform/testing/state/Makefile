#-------------------------------------------------------------------------
#
#  Copyright (c) 2018 Rajit Manohar
#
#  This program is free software; you can redistribute it and/or
#  modify it under the terms of the GNU General Public License
#  as published by the Free Software Foundation; either version 2
#  of the License, or (at your option) any later version.
#
#  This program is distributed in the hope that it will be useful,
#  but WITHOUT ANY WARRANTY; without even the implied warranty of
#  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
#  GNU General Public License for more details.
#
#  You should have received a copy of the GNU General Public License
#  along with this program; if not, write to the Free Software
#  Foundation, Inc., 51 Franklin Street, Fifth Floor,
#  Boston, MA  02110-1301, USA.
#
#-------------------------------------------------------------------------
BINARY=test_statepass.$(EXT)
REFRESH_BINARY=test_statepass_refresh.$(EXT)
LOOKUP_BINARY=test_statepass_lookup.$(EXT)

TARGETS=$(BINARY) $(REFRESH_BINARY) $(LOOKUP_BINARY)

OBJS=main.o
REFRESH_OBJS=refresh_main.o
LOOKUP_OBJS=lookup_main.o

SRCS=$(OBJS:.o=.cc) $(REFRESH_OBJS:.o=.cc) $(LOOKUP_OBJS:.o=.cc)

include $(VLSI_TOOLS_SRC)/scripts/Makefile.std

$(BINARY): $(LIB) $(OBJS) $(ACTPASSDEPEND)
	$(CXX) $(CFLAGS) $(OBJS) -o $(BINARY) $(LIBACTPASS)

$(REFRESH_BINARY): $(LIB) $(REFRESH_OBJS) $(ACTPASSDEPEND)
	$(CXX) $(CFLAGS) $(REFRESH_OBJS) -o $(REFRESH_BINARY) $(LIBACTPASS)

$(LOOKUP_BINARY): $(LIB) $(LOOKUP_OBJS) $(ACTPASSDEPEND)
	$(CXX) $(CFLAGS) $(LOOKUP_OBJS) -o $(LOOKUP_BINARY) $(LIBACTPASS)

-include Makefile.deps
