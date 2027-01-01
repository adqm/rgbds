#include "link/listing.hpp"

#include <fstream>
#include <stdint.h>
#include <stdio.h>
#include <string>
#include <vector>
#include <zlib.h>

#include "linkdefs.hpp"
#include "link/section.hpp"

struct Span {
    int section_id;
    int start;
    int size;
    bool is_data;
};

struct LineLabel {
    std::string name;
    int section_id;
    int start;
    int line_id;
};

struct Line {
    int id;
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

struct Binding {
    std::string var;
    int value;
    std::vector<int> line_ids;
};

static bool do_listing = false;
static std::string listing_path;
static FILE *listing_file;

static std::vector<Object> objects;
static std::vector<Section *> sections;
static std::vector<SourceFile> files;
static std::vector<Binding> bindings;
static std::vector<LineLabel> labels;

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

static void add_binding(std::string var, int value, int line_id) {
    for (unsigned int i=0; i < bindings.size(); i++) {
        if (bindings[i].value == value && bindings[i].var == var) {
            if (bindings[i].line_ids.back() != line_id) {
                bindings[i].line_ids.push_back(line_id);
            }
            return;
        }
    }

    Binding binding;
    binding.var = var;
    binding.value = value;
    binding.line_ids.push_back(line_id);
    bindings.push_back(binding);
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
            line.id = num_lines;
            num_lines++;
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
        } else if (type == "ref") {
            std::string name;
            int value;
            input >> name;
            input >> value;
            add_binding(name, value, files.back().lines.back().id);
        } else if (type == "label") {
            LineLabel label;
            input >> label.name;
            input >> label.section_id;
            input >> label.start;
            label.section_id += object.first_section; // original id is within the block
            label.line_id = files.back().lines.back().id;
            labels.push_back(label);
        } else if (type == "expand") {
            files.back().lines.back().is_expanded = true;
        } else if (type == "depth") {
            input >> files.back().lines.back().depth;
        }
    }
}

static void listing_write_checksum(Section &section) {
    fprintf(listing_file, ",crc32=0x%08lX", crc32(0, section.data.data(), section.size));
}

static void listing_write_section(int id) {
    Section &section = *sections[id];

    fprintf(listing_file, "seg\tid=%d,start=0x%06X,size=0x%04X", id, section.org, section.size);
    if (sectTypeHasData(section.type)) {
        int offset = section.org;
        if (section.bank > 0) {
            offset += (section.bank - 1) * 0x4000;
        }
        fprintf(listing_file, ",type=ro,ooffs=%d", offset);

        bool outside_header = offset >= 0x150 || offset + section.size <= 0x104;
        if (section.size > 0 && outside_header) {
            listing_write_checksum(section);
        }
        fprintf(listing_file, "\n");
    } else {
        fprintf(listing_file, ",type=rw,bank=%d\n", section.bank);
    }
}

static void listing_write_ref(Binding &binding, int id) {
    fprintf(listing_file, "sym\tid=%d,name=\"%s\",val=0x%X", id, binding.var.c_str(), binding.value);
    fprintf(listing_file, ",ref=%d", binding.line_ids[0]);
    for (unsigned int i=1; i < binding.line_ids.size(); i++) {
        fprintf(listing_file, "+%d", binding.line_ids[i]);
    }
    fprintf(listing_file, ",type=equ\n");
}

static void listing_write_label(LineLabel &label, int id) {
    int address = sections[label.section_id]->org + label.start;
    fprintf(listing_file, "sym\tid=%d,name=\"%s\",val=0x%X", id, label.name.c_str(), address);
    fprintf(listing_file, ",size=1,def=%d,seg=%d,type=lab\n", label.line_id, label.section_id);
}

static bool deemphasize_label(LineLabel &label) {
    // hack: mesen keeps the last name it encountered for each address.  this
    // tries to force writing less important labels first so they get
    // overridden by later (more important ones).  deemphasize labels at the
    // end of a section and local labels
    return label.name.find('.') != std::string::npos || label.start == sections[label.section_id]->size;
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

    fprintf(listing_file, "line\tid=%d,file=%d,line=%d", line.id, file_id, line_number);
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

    for (unsigned int i=0; i < bindings.size(); i++) {
        listing_write_ref(bindings[i], i);
    }
    // labels are `sym` as well, so ids continue after bindings
    unsigned int label_ix = bindings.size();
    for (unsigned int i=0; i < labels.size(); i++) {
        if (deemphasize_label(labels[i])) {
            listing_write_label(labels[i], label_ix+i);
        }
    }
    for (unsigned int i=0; i < labels.size(); i++) {
        if (!deemphasize_label(labels[i])) {
            listing_write_label(labels[i], label_ix+i);
        }
    }

    fclose(listing_file);
}
