// Reading the entity text: quoted strings and braces.
#ifndef HL_TEXT_SCAN_H
#define HL_TEXT_SCAN_H
const char *scan_token(const char *s, char *out, int size);    // the text after it, NULL at the end
int   scan_int(const char *s);
void  scan_vector(const char *s, float out[3]);                 // missing numbers are 0
#endif
