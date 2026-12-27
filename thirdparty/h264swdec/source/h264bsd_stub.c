/* Stub for the function h264bsd_sei.c references but upstream never defines
   (h264bsdDecRefPicMarking, called for the dec_ref_pic_marking repetition SEI).
   Returns HANTRO_NOK so that this SEI path fails gracefully and the message is
   skipped. C linking is name-based; the pointer arguments are ABI-compatible
   with the real signature. See README.md. */
unsigned int h264bsdDecRefPicMarking(void *a, void *b, unsigned int c, unsigned int d)
{
    (void)a; (void)b; (void)c; (void)d;
    return 1; /* HANTRO_NOK */
}
