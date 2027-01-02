// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * learntest: what ../src/thermostat.c learns about the house from the water,
 * for run.sh. Mornings played back a minute at a time (room, water): the heat
 * comes on, the room follows after a few minutes, and cools again.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static time_t sim_now = 1766570400;
static time_t sim_time(time_t *t)
{
	if (t)
		*t = sim_now;
	return sim_now;
}
#define time sim_time
#include "../src/thermostat.c"
#undef time

static int bad;

static void minute(double room, double water, int heating)
{
	for (int i = 0; i < 6; i++, sim_now += 10) {
		th.flow_meas = water;
		th.ret_meas = th.modulation = -1;
		th.flame = heating;
		th.can_heat = 1;
		th_tick(1, round(room * 100) / 100, heating, 1, 52, 0, 1, 6);
	}
}

/* rise: degrees a minute the water comes up; top: where it stays; report 0:
   the boiler gives no reading of it */
static void house(const char *what, double rise, double top, int report, double lo, double hi)
{
	FILE *f = fopen(SAVE_FILE, "w");

	fprintf(f, "hvac=heat\ntarget=15\npreset=manual\nfactor=0.0018\nown_offset=1\n"
		"measured=0.0018 0.0018 0.0018\nkloss=0.00065\nkloss_n=5\n");
	fclose(f);
	n_meas = n_after = n_k = h_n = 0;
	th_init();
	for (int day = 0; day < 10; day++) {
		double room = 15.2, water = 20;

		th_command("target 15");
		for (int m = 0; m < 180; m++, room -= 0.0003)
			minute(room, 20, 0);
		room = 15.2;
		th_command("target 21");	/* the most water, all the time */
		for (int m = 0; m < 34; m++) {
			water = fmin(top, water + rise);
			if (m > 6)
				room += 0.075;	/* 0.0022 per degree of 52 */
			minute(room, report ? water : -1, 1);
		}
		th_command("target 15");
		for (int m = 0; m < 200; m++, room = fmax(15.2, room - 0.0105))
			minute(room, 20, 0);
	}
	printf("%s  learned from %s: %.5f (wants %.4f - %.4f)\n",
	       th.factor >= lo && th.factor <= hi ? "ok  " : "FAIL", what, th.factor, lo, hi);
	bad += !(th.factor >= lo && th.factor <= hi);
}

static void expect(const char *what, double v, double lo, double hi)
{
	printf("%s  %s: %.5f (wants %.4f - %.4f)\n", v >= lo && v <= hi ? "ok  " : "FAIL",
	       what, v, lo, hi);
	bad += !(v >= lo && v <= hi);
}

static void start(double factor, double offset)
{
	FILE *f = fopen(SAVE_FILE, "w");

	fprintf(f, "hvac=heat\ntarget=19\npreset=manual\nfactor=%f\noffset=%f\nown_offset=1\n"
		"measured=%f %f %f\nkloss=0.00065\nkloss_n=5\n",
		factor, offset, factor, factor, factor);
	fclose(f);
	n_meas = n_after = n_k = h_n = minutes = off_n = full_minutes = unmeasured = 0;
	off_sum = full_sum = 0;
	th_init();
	th_command("target 19");
}

/* a factor that is too high: the offset moves along when it goes down, it
   goes down when nothing is measured for days, a room that does not rise
   teaches nothing */
static void too_high(void)
{
	double water;

	start(0.0042, -0.9);
	for (int m = 0; m < 5; m++)
		minute(19, 30, 1);
	water = th.out;
	set_factor(0.0030);
	minute(19, 30, 1);
	expect("water asked for at the target, after a lower factor", th.out - water, -0.3, 0.3);

	start(0.0042, -0.9);
	for (int m = 0; m < 40 * 60; m++)
		minute(18.99, 36, 1);
	expect("nothing measured for 40 hours: the factor stays", th.factor, 0.0042, 0.0042);
	for (int m = 0; m < 8 * 1440 - 40 * 60; m++)
		minute(18.99, 36, 1);
	expect("nothing measured for eight days: lower", th.factor, 0.0010, 0.0035);

	/* one afternoon with a stove in between: the count waits, it does not
	   start again */
	start(0.0042, -0.9);
	for (int m = 0; m < 40 * 60; m++)
		minute(18.99, 36, 1);
	water = th.offset;
	for (int m = 0; m < 240; m++)
		minute(19.7, 36, 1);
	expect("a warm afternoon: the offset", th.offset, -0.4, -0.2);
	for (int m = 0; m < 240; m++)
		minute(19 + water - th.offset, 36, 1);
	for (int m = 0; m < 14 * 60; m++)
		minute(18.99, 36, 1);
	expect("nothing measured for 62 hours, one warm afternoon: lower", th.factor, 0.0030, 0.0041);

	start(0.0042, -0.2);
	for (int m = 0; m < 8 * 1440; m++)
		minute(19, 36, 1);
	expect("nothing measured, a small offset: the factor stays", th.factor, 0.0042, 0.0042);

	start(0.0020, 0);
	th_command("target 25");
	for (int m = 0; m < 30; m++)
		minute(19, 52, 1);
	th_command("target 15");
	for (int m = 0; m < 5; m++)
		minute(19, 30, 0);
	expect("the most water, but the room did not rise: not counted", n_meas, 3, 3);
}

int main(void)
{
	too_high();
	house("a boiler that does not report its water", 0.7, 52, 0, 0.0018, 0.0028);
	house("water that takes 45 minutes to come up", 0.7, 52, 1, 0.0018, 0.0028);
	house("water that is there in 5 minutes", 7, 52, 1, 0.0018, 0.0028);
	/* the same warmth from 36 degrees: this house needs less */
	house("a source that stays at 36", 7, 36, 1, 0.0032, 0.0050);
	return bad != 0;
}
