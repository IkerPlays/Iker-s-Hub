CFLAGS := -g -Wall -Wextra -Werror -fsanitize=address,undefined -I../source -I../vendor/cjson
SOURCES := test_core.c ../source/core/util.c ../source/core/zip.c ../source/core/catalog_parse.c ../source/core/http.c ../source/core/wav.c ../source/core/synth.c

check: test_core
	./test_core

test_core: $(SOURCES) ../vendor/cjson/cJSON.c
	$(CC) $(CFLAGS) -c ../vendor/cjson/cJSON.c -o cjson.o
	$(CC) $(CFLAGS) $(SOURCES) cjson.o -lz -lm -o $@
