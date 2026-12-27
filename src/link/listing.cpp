#include "link/listing.hpp"

#include <fstream>
#include <stdio.h>
#include <string>
#include <vector>

#include "linkdefs.hpp"
#include "link/section.hpp"

struct Span {
    int section_id;
    int start;
    int size;
    bool is_data;
};

struct Line {
    std::string text;
    std::vector<Span> spans;
    bool is_expanded = false;
    int depth = 0; // how many layers of macros/loops
};

struct SourceFile {
    std::string name;
    std::vector<Line> lines;
};

struct Object {
    std::string path;
    int first_section;
};

static bool do_listing = false;
static std::string listing_path;
static FILE *listing_file;

static std::vector<Object> objects;
static std::vector<Section *> sections;
static std::vector<SourceFile> files;

static int num_lines;
static int num_spans;

void listing_open(std::string path) {
    do_listing = true;
    listing_path = path;
}

void listing_new_object(std::string path) {
    if (!do_listing) {
        return;
    }

    Object object;
    object.path = path;
    object.first_section = sections.size();
    objects.push_back(object);
}

void listing_new_section(Section &section) {
    if (!do_listing) {
        return;
    }

    sections.push_back(&section);
}

static void listing_read_object(Object &object) {
    std::ifstream input(object.path + ".rgblst");

    std::string first_row;
    std::getline(input, first_row);
    if (first_row != std::string("rgblst ") + RGBDS_LISTING_REV) {
        return;
    }

    std::string type;
    while (input >> type) {
        if (type == "file") {
            SourceFile file;
            input.get(); // skip the space
            std::getline(input, file.name);
            files.push_back(file);
        } else if (type == "text") {
            Line line;
            input.get();
            std::getline(input, line.text);
            files.back().lines.push_back(line);
        } else if (type == "span") {
            Span span;
            input >> span.section_id;
            input >> span.start;
            input >> span.size;
            input >> span.is_data;
            span.section_id += object.first_section;
            files.back().lines.back().spans.push_back(span);
        } else if (type == "expand") {
            files.back().lines.back().is_expanded = true;
        } else if (type == "depth") {
            input >> files.back().lines.back().depth;
        }
    }
}

static void listing_write_section(int id) {
    Section &section = *sections[id];

    fprintf(listing_file, "seg\tid=%d,start=0x%06X,size=0x%04X", id, section.org, section.size);
    if (sectTypeHasData(section.type)) {
        int offset = section.org;
        if (section.bank > 0) {
            offset += (section.bank - 1) * 0x4000;
        }
        fprintf(listing_file, ",type=ro,ooffs=%d\n", offset);
    } else {
        fprintf(listing_file, ",type=rw\n");
    }
}

static void listing_write_line(Line &line, int file_id, int line_number) {
    std::string span_ids;
    for (unsigned int i=0; i < line.spans.size(); i++) {
        Span &span = line.spans[i];
        fprintf(listing_file, "span\tid=%d,seg=%d", num_spans, span.section_id);
        fprintf(listing_file, ",start=%d,size=%d", span.start, span.size);
        if (span.is_data) {
            fprintf(listing_file, ",type=1");
        }
        fprintf(listing_file, "\n");

        if (span_ids != "") {
            span_ids += "+";
        }
        span_ids += std::to_string(num_spans);
        num_spans++;
    }

    fprintf(listing_file, "line\tid=%d,file=%d,line=%d", num_lines, file_id, line_number);
    if (span_ids != "") {
        fprintf(listing_file, ",span=%s", span_ids.c_str());
    }
    if (line.is_expanded) {
        fprintf(listing_file, ",expand=1");
    }
    if (line.depth > 0) {
        fprintf(listing_file, ",type=2,count=%d", line.depth);
    }
    fprintf(listing_file, "\ntext\t%s\n", line.text.c_str());
    num_lines++;
}

void listing_write() {
    if (!do_listing) {
        return;
    }

    for (unsigned int i=0; i < objects.size(); i++) {
        listing_read_object(objects[i]);
    }

    listing_file = fopen(listing_path.c_str(), "wb");
    fprintf(listing_file, "rgbdbg\tversion=%s\n", RGBDS_DEBUG_REV);

    for (unsigned int i=0; i < sections.size(); i++) {
        listing_write_section(i);
    }
    for (unsigned int i=0; i < files.size(); i++) {
        fprintf(listing_file, "file\tid=%d,name=\"%s\"\n", i, files[i].name.c_str());
        for (unsigned int j=0; j < files[i].lines.size(); j++) {
            listing_write_line(files[i].lines[j], i, j+1);
        }
    }

    fclose(listing_file);
}
