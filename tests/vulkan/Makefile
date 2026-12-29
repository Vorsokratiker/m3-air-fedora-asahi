# Built by build.sh inside the container; needs vulkan-headers,
# vulkan-loader-devel and glslang.
CFLAGS ?= -O2 -g -Wall
PROGS = vkinfo vkcompute vkbuffer vkcompile vktri

all: $(PROGS)

%.h: shaders/%
	glslangValidator -V --target-env vulkan1.0 -x -o $@.body $<
	{ echo '{'; cat $@.body; echo '}'; } > $@
	rm -f $@.body

vkcompute: index3.comp.h
vkbuffer: mix.comp.h
vktri: tri.vert.h tri.frag.h

%: %.c vkutil.h
	$(CC) $(CFLAGS) -I. -o $@ $< -lvulkan

clean:
	rm -f $(PROGS) *.comp.h *.vert.h *.frag.h *.body

.PHONY: all clean
