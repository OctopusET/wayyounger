#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/signalfd.h>
#include <time.h>
#include <unistd.h>

#include <wayland-client.h>
#include "wlr-layer-shell-unstable-v1-client-protocol.h"

/* 8x8 bitmap font for digits 0-9 and '.' */
static const uint8_t font_glyphs[11][8] = {
	/* 0 */ {0x3C, 0x66, 0x6E, 0x7E, 0x76, 0x66, 0x3C, 0x00},
	/* 1 */ {0x18, 0x38, 0x18, 0x18, 0x18, 0x18, 0x7E, 0x00},
	/* 2 */ {0x3C, 0x66, 0x06, 0x0C, 0x18, 0x30, 0x7E, 0x00},
	/* 3 */ {0x3C, 0x66, 0x06, 0x1C, 0x06, 0x66, 0x3C, 0x00},
	/* 4 */ {0x0C, 0x1C, 0x3C, 0x6C, 0x7E, 0x0C, 0x0C, 0x00},
	/* 5 */ {0x7E, 0x60, 0x7C, 0x06, 0x06, 0x66, 0x3C, 0x00},
	/* 6 */ {0x1C, 0x30, 0x60, 0x7C, 0x66, 0x66, 0x3C, 0x00},
	/* 7 */ {0x7E, 0x06, 0x0C, 0x18, 0x18, 0x18, 0x18, 0x00},
	/* 8 */ {0x3C, 0x66, 0x66, 0x3C, 0x66, 0x66, 0x3C, 0x00},
	/* 9 */ {0x3C, 0x66, 0x66, 0x3E, 0x06, 0x0C, 0x38, 0x00},
	/* . */ {0x00, 0x00, 0x00, 0x00, 0x00, 0x18, 0x18, 0x00},
};

struct output {
	struct wl_output *wl_output;
	struct wl_surface *surface;
	struct zwlr_layer_surface_v1 *layer_surface;
	struct wl_buffer *buffer;
	uint32_t *buf;
	int fd;
	int width;
	int height;
	bool configured;
	struct output *next;
};

static struct {
	struct wl_display *display;
	struct wl_registry *registry;
	struct wl_compositor *compositor;
	struct wl_shm *shm;
	struct zwlr_layer_shell_v1 *layer_shell;
	struct output *outputs;
	struct timespec birth;
	uint32_t bg;
	uint32_t fg;
	int scale;
	bool transparent;
} state;

static int glyph_index(char c)
{
	if (c >= '0' && c <= '9')
		return c - '0';
	if (c == '.')
		return 10;
	return -1;
}

static void render_glyph(uint32_t *buf, int stride, int x, int y,
			  int idx, uint32_t fg, int scale)
{
	for (int row = 0; row < 8; row++) {
		uint8_t bits = font_glyphs[idx][row];
		for (int col = 0; col < 8; col++) {
			if (bits & (0x80 >> col)) {
				for (int sy = 0; sy < scale; sy++)
					for (int sx = 0; sx < scale; sx++)
						buf[(y + row * scale + sy) * stride +
						    (x + col * scale + sx)] = fg;
			}
		}
	}
}

static void render(struct output *out)
{
	if (!out->configured || !out->buf)
		return;

	int stride = out->width;

	/* clear background */
	for (int i = 0; i < out->width * out->height; i++)
		out->buf[i] = state.bg;

	/* calculate age */
	struct timespec now;
	clock_gettime(CLOCK_REALTIME, &now);
	double secs = (double)(now.tv_sec - state.birth.tv_sec) +
		      (double)(now.tv_nsec - state.birth.tv_nsec) / 1e9;
	double age = secs / (365.25 * 86400.0);

	char text[32];
	snprintf(text, sizeof(text), "%.9f", age);

	int len = (int)strlen(text);
	int glyph_w = 8 * state.scale;
	int glyph_h = 8 * state.scale;
	int total_w = len * glyph_w;
	int x0 = (out->width - total_w) / 2;
	int y0 = (out->height - glyph_h) / 2;

	for (int i = 0; i < len; i++) {
		int idx = glyph_index(text[i]);
		if (idx >= 0)
			render_glyph(out->buf, stride, x0 + i * glyph_w, y0,
				     idx, state.fg, state.scale);
	}

	wl_surface_attach(out->surface, out->buffer, 0, 0);
	wl_surface_damage_buffer(out->surface, 0, 0, out->width, out->height);
	wl_surface_commit(out->surface);
}

static void create_buffer(struct output *out)
{
	if (out->buf) {
		munmap(out->buf, out->width * out->height * 4);
		close(out->fd);
		wl_buffer_destroy(out->buffer);
	}

	size_t size = (size_t)out->width * out->height * 4;
	int fd = memfd_create("wayyounger", MFD_CLOEXEC);
	ftruncate(fd, size);
	out->buf = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
	out->fd = fd;

	struct wl_shm_pool *pool = wl_shm_create_pool(state.shm, fd, size);
	out->buffer = wl_shm_pool_create_buffer(pool, 0, out->width,
						out->height, out->width * 4,
						state.transparent ? WL_SHM_FORMAT_ARGB8888
								  : WL_SHM_FORMAT_XRGB8888);
	wl_shm_pool_destroy(pool);
}

static void layer_surface_configure(void *data,
				    struct zwlr_layer_surface_v1 *surface,
				    uint32_t serial, uint32_t w, uint32_t h)
{
	struct output *out = data;
	zwlr_layer_surface_v1_ack_configure(surface, serial);

	if ((int)w != out->width || (int)h != out->height) {
		out->width = w;
		out->height = h;
		create_buffer(out);
	}
	out->configured = true;
	render(out);
}

static void layer_surface_closed(void *data,
				 struct zwlr_layer_surface_v1 *surface)
{
	(void)surface;
	struct output *out = data;
	if (out->buf) {
		wl_buffer_destroy(out->buffer);
		out->buffer = NULL;
		munmap(out->buf, out->width * out->height * 4);
		close(out->fd);
		out->buf = NULL;
	}
	if (out->layer_surface) {
		zwlr_layer_surface_v1_destroy(out->layer_surface);
		out->layer_surface = NULL;
	}
	if (out->surface) {
		wl_surface_destroy(out->surface);
		out->surface = NULL;
	}
	out->configured = false;
}

static const struct zwlr_layer_surface_v1_listener layer_surface_listener = {
	.configure = layer_surface_configure,
	.closed = layer_surface_closed,
};

static void create_layer_surface(struct output *out)
{
	out->surface = wl_compositor_create_surface(state.compositor);

	struct wl_region *input = wl_compositor_create_region(state.compositor);
	wl_surface_set_input_region(out->surface, input);
	wl_region_destroy(input);

	out->layer_surface = zwlr_layer_shell_v1_get_layer_surface(
		state.layer_shell, out->surface, out->wl_output,
		state.transparent ? ZWLR_LAYER_SHELL_V1_LAYER_BOTTOM
				  : ZWLR_LAYER_SHELL_V1_LAYER_BACKGROUND,
		"wayyounger");

	zwlr_layer_surface_v1_set_anchor(out->layer_surface,
		ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP |
		ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM |
		ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT |
		ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT);
	zwlr_layer_surface_v1_set_exclusive_zone(out->layer_surface, -1);

	zwlr_layer_surface_v1_add_listener(out->layer_surface,
					   &layer_surface_listener, out);
	wl_surface_commit(out->surface);
}

static void output_geometry(void *data, struct wl_output *output,
			    int32_t x, int32_t y, int32_t pw, int32_t ph,
			    int32_t subpixel, const char *make,
			    const char *model, int32_t transform)
{
	(void)data; (void)output; (void)x; (void)y; (void)pw; (void)ph;
	(void)subpixel; (void)make; (void)model; (void)transform;
}

static void output_mode(void *data, struct wl_output *output,
			uint32_t flags, int32_t w, int32_t h, int32_t refresh)
{
	(void)data; (void)output; (void)flags; (void)w; (void)h; (void)refresh;
}

static void output_done(void *data, struct wl_output *output)
{
	(void)output;
	struct output *out = data;
	if (!out->surface)
		create_layer_surface(out);
}

static void output_scale(void *data, struct wl_output *output, int32_t factor)
{
	(void)data; (void)output; (void)factor;
}

static const struct wl_output_listener output_listener = {
	.geometry = output_geometry,
	.mode = output_mode,
	.done = output_done,
	.scale = output_scale,
};

static void registry_global(void *data, struct wl_registry *registry,
			    uint32_t name, const char *interface,
			    uint32_t version)
{
	(void)data; (void)version;
	if (strcmp(interface, wl_compositor_interface.name) == 0) {
		state.compositor = wl_registry_bind(registry, name,
						    &wl_compositor_interface, 4);
	} else if (strcmp(interface, wl_shm_interface.name) == 0) {
		state.shm = wl_registry_bind(registry, name,
					     &wl_shm_interface, 1);
	} else if (strcmp(interface, wl_output_interface.name) == 0) {
		struct output *out = calloc(1, sizeof(*out));
		out->wl_output = wl_registry_bind(registry, name,
						  &wl_output_interface, 2);
		wl_output_add_listener(out->wl_output, &output_listener, out);
		out->next = state.outputs;
		state.outputs = out;
	} else if (strcmp(interface,
			 zwlr_layer_shell_v1_interface.name) == 0) {
		state.layer_shell = wl_registry_bind(
			registry, name, &zwlr_layer_shell_v1_interface, 1);
	}
}

static void registry_global_remove(void *data, struct wl_registry *registry,
				   uint32_t name)
{
	(void)data; (void)registry; (void)name;
}

static const struct wl_registry_listener registry_listener = {
	.global = registry_global,
	.global_remove = registry_global_remove,
};

static uint32_t parse_hex_color(const char *hex)
{
	uint32_t c = (uint32_t)strtoul(hex, NULL, 16);
	return 0xFF000000 | c;
}

static bool parse_birthdate(const char *str, struct timespec *ts)
{
	struct tm tm = {0};
	char *end;

	/* try YYYY-MM-DDTHH:MM:SS */
	end = strptime(str, "%Y-%m-%dT%H:%M:%S", &tm);
	if (!end || *end != '\0') {
		/* try YYYY-MM-DD */
		end = strptime(str, "%Y-%m-%d", &tm);
		if (!end || *end != '\0')
			return false;
	}

	tm.tm_isdst = -1;
	time_t t = mktime(&tm);
	if (t == (time_t)-1)
		return false;

	ts->tv_sec = t;
	ts->tv_nsec = 0;
	return true;
}

static void usage(const char *prog)
{
	fprintf(stderr,
		"Usage: %s [options] <birthdate>\n"
		"\n"
		"  birthdate: YYYY-MM-DDTHH:MM:SS or YYYY-MM-DD\n"
		"\n"
		"Options:\n"
		"  -s <scale>  font scale factor (default: 8)\n"
		"  -bg <hex>   background color (default: ffffff)\n"
		"  -fg <hex>   text color (default: 494949)\n"
		"  -t          transparent background (overlay on wallpaper)\n",
		prog);
}

int main(int argc, char *argv[])
{
	state.bg = 0xFFFFFFFF;
	state.fg = 0xFF494949;
	state.scale = 8;

	const char *birthdate = NULL;

	for (int i = 1; i < argc; i++) {
		if (strcmp(argv[i], "-s") == 0 && i + 1 < argc) {
			state.scale = atoi(argv[++i]);
		} else if (strcmp(argv[i], "-bg") == 0 && i + 1 < argc) {
			state.bg = parse_hex_color(argv[++i]);
		} else if (strcmp(argv[i], "-fg") == 0 && i + 1 < argc) {
			state.fg = parse_hex_color(argv[++i]);
		} else if (strcmp(argv[i], "-t") == 0) {
			state.transparent = true;
			state.bg = 0x00000000;
		} else if (strcmp(argv[i], "-h") == 0 ||
			   strcmp(argv[i], "--help") == 0) {
			usage(argv[0]);
			return 0;
		} else if (!birthdate) {
			birthdate = argv[i];
		} else {
			usage(argv[0]);
			return 1;
		}
	}

	if (!birthdate) {
		usage(argv[0]);
		return 1;
	}

	if (!parse_birthdate(birthdate, &state.birth)) {
		fprintf(stderr, "Invalid birthdate: %s\n", birthdate);
		return 1;
	}

	state.display = wl_display_connect(NULL);
	if (!state.display) {
		fprintf(stderr, "Failed to connect to Wayland display\n");
		return 1;
	}

	state.registry = wl_display_get_registry(state.display);
	wl_registry_add_listener(state.registry, &registry_listener, NULL);
	wl_display_roundtrip(state.display);
	wl_display_roundtrip(state.display);

	if (!state.compositor || !state.shm || !state.layer_shell) {
		fprintf(stderr, "Missing required Wayland interfaces\n");
		return 1;
	}

	/* signal handling */
	sigset_t mask;
	sigemptyset(&mask);
	sigaddset(&mask, SIGINT);
	sigaddset(&mask, SIGTERM);
	sigprocmask(SIG_BLOCK, &mask, NULL);
	int sfd = signalfd(-1, &mask, SFD_CLOEXEC);

	struct pollfd fds[2] = {
		{.fd = wl_display_get_fd(state.display), .events = POLLIN},
		{.fd = sfd, .events = POLLIN},
	};

	while (true) {
		wl_display_flush(state.display);

		int ret = poll(fds, 2, 100);
		if (ret < 0 && errno != EINTR)
			break;

		if (fds[1].revents & POLLIN)
			break;

		if (fds[0].revents & POLLIN) {
			if (wl_display_dispatch(state.display) < 0)
				break;
		}

		/* re-render all outputs on timeout */
		for (struct output *out = state.outputs; out; out = out->next)
			render(out);
	}

	/* cleanup */
	for (struct output *out = state.outputs; out;) {
		struct output *next = out->next;
		if (out->buf) {
			wl_buffer_destroy(out->buffer);
			munmap(out->buf, out->width * out->height * 4);
			close(out->fd);
		}
		if (out->layer_surface)
			zwlr_layer_surface_v1_destroy(out->layer_surface);
		if (out->surface)
			wl_surface_destroy(out->surface);
		if (out->wl_output)
			wl_output_destroy(out->wl_output);
		free(out);
		out = next;
	}

	if (state.layer_shell)
		zwlr_layer_shell_v1_destroy(state.layer_shell);
	wl_registry_destroy(state.registry);
	wl_display_disconnect(state.display);
	close(sfd);

	return 0;
}
