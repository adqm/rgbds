#ifndef RGBDS_ASM_LISTING_HPP
#define RGBDS_ASM_LISTING_HPP

#include <stdint.h>
#include <string>

struct Section;

int listing_current_line_length();
void listing_truncate_current_line(int size);

void listing_open(std::string path);
void listing_write();

void listing_new_file(std::string name);
void listing_new_macro();
void listing_new_loop(int iteration);
void listing_end_block();
void listing_new_line();
void listing_new_reference(std::string var, int val);
void listing_add_char(int c);
void listing_add_text(std::string text);
void listing_new_byte(Section &section, int offset);
void listing_mark_data();
void listing_new_label(std::string name);

#endif
