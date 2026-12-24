#ifndef RGBDS_LINK_LISTING_HPP
#define RGBDS_LINK_LISTING_HPP

#include <string>

struct Section;

void listing_open(std::string path);
void listing_write();

void listing_new_object(std::string path);
void listing_new_section(Section &section);

#endif
