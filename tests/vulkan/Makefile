# Built by build.sh inside the container; needs vulkan-headers,
# vulkan-loader-devel, glslang, and libglvnd-devel for gltri.
CFLAGS ?= -O2 -g -Wall
PROGS = vkinfo vkcompute vkbuffer vkcompile vktri gltri vkwin vkcopy vkmrt vkbc vkimage vkindirect vklayers vkstores vkrobust vkvert vksamples vktime vksize vkpass vkskip vkgeom vkmerge

all: $(PROGS)

%.h: shaders/%
	glslangValidator -V --target-env vulkan1.0 -x -o $@.body $<
	{ echo '{'; cat $@.body; echo '}'; } > $@
	rm -f $@.body

vkcompute: index3.comp.h
vkskip: skip.comp.h
vkgeom: geom.vert.h
vkbuffer: mix.comp.h
vkmrt: mrt.vert.h mrt.frag.h mrtu.frag.h mrti.frag.h
stor.h: storgen.sh shaders/stor.comp
	./storgen.sh

vkindirect: ind.vert.h ind.frag.h ind.comp.h count.comp.h
vklayers: layers.vert.h layers.frag.h
storese.frag.h: shaders/stores.frag
	glslangValidator -V --target-env vulkan1.0 -DEARLY -x -o $@.body $<
	{ echo '{'; cat $@.body; echo '}'; } > $@
	rm -f $@.body

vkvert: vert.vert.h vert.frag.h vert.comp.h
vksize: size.vert.h size.frag.h
vksamples: samples.vert.h samples.frag.h
vkrobust: robust.vert.h none.frag.h
vkstores: stores.vert.h stores.frag.h storese.frag.h
vkimage: stor.h imgatomic.comp.h
vktri: tri.vert.h tri.frag.h tex.vert.h tex.frag.h

XDG = /usr/share/wayland-protocols/stable/xdg-shell/xdg-shell.xml

xdg-shell.h:
	wayland-scanner client-header $(XDG) $@

xdg-shell.c:
	wayland-scanner private-code $(XDG) $@

vkwin: vkwin.c vkutil.h xdg-shell.h xdg-shell.c tri.vert.h tri.frag.h
	$(CC) $(CFLAGS) -I. -o $@ vkwin.c xdg-shell.c -lvulkan -lwayland-client

gltri: gltri.c
	$(CC) $(CFLAGS) -o $@ $< -lEGL -lGLESv2

%: %.c vkutil.h
	$(CC) $(CFLAGS) -I. -o $@ $< -lvulkan

clean:
	rm -f $(PROGS) stor.h xdg-shell.* *.comp.h *.vert.h *.frag.h *.body

.PHONY: all clean
