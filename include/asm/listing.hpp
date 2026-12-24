#ifndef RGBDS_ASM_LISTING_HPP
#define RGBDS_ASM_LISTING_HPP

#include <stdint.h>
#include <string>

struct Section;

void listing_open(std::string path);
void listing_write();

void listing_new_file(std::string name);
void listing_end_file();
void listing_new_line();
void listing_new_byte(Section &section, int offset);
void listing_mark_data();

#endif
