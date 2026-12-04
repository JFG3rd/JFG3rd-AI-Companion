# speexdsp 1.2.1 (xiph.org, BSD-3-Clause, see COPYING): the acoustic echo canceller (mdf.c) and the
# preprocessor with residual-echo suppression (preprocess.c), for barge-in by voice (slice F).
idf_component_register(
    SRCS
        "src/mdf.c"
        "src/preprocess.c"
        "src/filterbank.c"
        "src/fftwrap.c"
        "src/kiss_fft.c"
        "src/kiss_fftr.c"
    INCLUDE_DIRS "include"
    PRIV_INCLUDE_DIRS "src"
    PRIV_REQUIRES heap log
)
target_compile_definitions(${COMPONENT_LIB} PRIVATE HAVE_CONFIG_H)
# Upstream code as it is: its warnings are not ours to fix.
target_compile_options(${COMPONENT_LIB} PRIVATE -O3 -ffast-math -w)
