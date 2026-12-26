#pragma once
// KomaXmpSidecar.hpp — Standards-Compliant Adobe XMP Sidecar (.xmp) Reader & Writer.
// Enables bidirectional rating/color-label interoperability with Lightroom Classic, Capture One,
// Adobe Bridge & Photo Mechanic without ever modifying original RAW/JPEG files.

#import <Foundation/Foundation.h>
#include <algorithm>
#include <string>

namespace KomaXmpSidecar {

struct SidecarMeta {
    bool found = false;
    int rating = -1;     // -1 = absent, 0..5 = valid rating
    int colorTag = -1;   // -1 = absent, 0..7 = Koma color tag
    NSString* recipeId = nil;
};

static inline NSString* sidecar_path_for_photo(NSString* photoPath, bool checkExistingCase = true) {
    if (!photoPath.length) return nil;
    NSString* base = photoPath.stringByDeletingPathExtension;
    NSString* lower = [base stringByAppendingPathExtension:@"xmp"];
    if (checkExistingCase) {
        NSFileManager* fm = NSFileManager.defaultManager;
        if ([fm fileExistsAtPath:lower]) return lower;
        NSString* upper = [base stringByAppendingPathExtension:@"XMP"];
        if ([fm fileExistsAtPath:upper]) return upper;
    }
    return lower;
}

static inline int label_to_color_tag(NSString* label) {
    if (!label.length) return 0;
    NSString* l = label.lowercaseString;
    if ([l containsString:@"red"] || [l containsString:@"红"]) return 1;
    if ([l containsString:@"orange"] || [l containsString:@"橙"]) return 2;
    if ([l containsString:@"yellow"] || [l containsString:@"黄"]) return 3;
    if ([l containsString:@"green"] || [l containsString:@"绿"]) return 4;
    if ([l containsString:@"cyan"] || [l containsString:@"青"]) return 5;
    if ([l containsString:@"blue"] || [l containsString:@"蓝"]) return 6;
    if ([l containsString:@"purple"] || [l containsString:@"magenta"] || [l containsString:@"紫"]) return 7;
    return 0;
}

static inline NSString* color_tag_to_label(int tag) {
    switch (tag) {
        case 1: return @"Red";
        case 2: return @"Orange";
        case 3: return @"Yellow";
        case 4: return @"Green";
        case 5: return @"Cyan";
        case 6: return @"Blue";
        case 7: return @"Purple";
        default: return @"";
    }
}

static inline NSString* extract_xmp_value(NSString* xml, NSString* tagName) {
    if (!xml.length || !tagName.length) return nil;
    // Match attribute form: tagName="value"
    NSString* attrPat = [NSString stringWithFormat:@"%@\\s*=\\s*\"([^\"]*)\"", tagName];
    NSRegularExpression* reAttr = [NSRegularExpression regularExpressionWithPattern:attrPat options:0 error:nil];
    NSTextCheckingResult* m1 = [reAttr firstMatchInString:xml options:0 range:NSMakeRange(0, xml.length)];
    if (m1 && m1.numberOfRanges >= 2) {
        return [xml substringWithRange:[m1 rangeAtIndex:1]];
    }
    // Match element form: <tagName>value</tagName>
    NSString* elemPat = [NSString stringWithFormat:@"<%@>([^<]*)</%@>", tagName, tagName];
    NSRegularExpression* reElem = [NSRegularExpression regularExpressionWithPattern:elemPat options:0 error:nil];
    NSTextCheckingResult* m2 = [reElem firstMatchInString:xml options:0 range:NSMakeRange(0, xml.length)];
    if (m2 && m2.numberOfRanges >= 2) {
        return [[xml substringWithRange:[m2 rangeAtIndex:1]] stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet];
    }
    return nil;
}

[[maybe_unused]] static SidecarMeta read_sidecar(NSString* photoPath) {
    SidecarMeta out;
    NSString* xp = sidecar_path_for_photo(photoPath, true);
    if (!xp.length || ![NSFileManager.defaultManager fileExistsAtPath:xp]) return out;
    NSString* xml = [NSString stringWithContentsOfFile:xp encoding:NSUTF8StringEncoding error:nil];
    if (!xml.length) return out;
    out.found = true;

    NSString* rStr = extract_xmp_value(xml, @"xmp:Rating");
    if (rStr.length) {
        int r = [rStr intValue];
        if (r >= 0 && r <= 5) out.rating = r;
    }
    NSString* lStr = extract_xmp_value(xml, @"xmp:Label");
    if (lStr.length) {
        out.colorTag = label_to_color_tag(lStr);
    }
    NSString* rec = extract_xmp_value(xml, @"koma:RecipeId");
    if (rec.length) out.recipeId = rec;
    return out;
}

static inline NSString* xml_escape(NSString* s) {
    if (!s.length) return @"";
    NSMutableString* m = [s mutableCopy];
    [m replaceOccurrencesOfString:@"&" withString:@"&amp;" options:0 range:NSMakeRange(0, m.length)];
    [m replaceOccurrencesOfString:@"\"" withString:@"&quot;" options:0 range:NSMakeRange(0, m.length)];
    [m replaceOccurrencesOfString:@"<" withString:@"&lt;" options:0 range:NSMakeRange(0, m.length)];
    [m replaceOccurrencesOfString:@">" withString:@"&gt;" options:0 range:NSMakeRange(0, m.length)];
    return m;
}

static inline void set_or_replace_xml_attr(NSXMLElement* elem, NSString* name, NSString* value) {
    if (!elem || !name.length) return;
    [elem removeAttributeForName:name];
    if (value.length) {
        [elem addAttribute:[NSXMLNode attributeWithName:name stringValue:value]];
    }
}

static inline void ensure_xml_namespace(NSXMLElement* elem, NSString* prefix, NSString* uri) {
    if (!elem || !prefix.length || !uri.length) return;
    if (![elem resolveNamespaceForName:prefix]) {
        [elem addNamespace:[NSXMLNode namespaceWithName:prefix stringValue:uri]];
    }
}

// Atomically write (or non-destructively merge into an existing) standards-compliant Adobe XMP sidecar
// next to `photoPath`. Never modifies the source image file, and preserves all third-party XMP namespaces
// (Lightroom crs:, Dublin Core dc:subject/rights, photoshop:, exif:, etc.) when an .xmp already exists.
[[maybe_unused]] static bool write_sidecar(NSString* photoPath, int rating, int colorTag, BOOL favorite, NSDictionary* edit, NSString* __autoreleasing* outPath = nil) {
    NSString* xp = sidecar_path_for_photo(photoPath, true);
    if (!xp.length) return false;
    const int safeRating = std::clamp(rating, 0, 5);
    NSString* label = color_tag_to_label(colorTag);
    NSString* recipeId = [edit[@"recipeId"] isKindOfClass:[NSString class]] ? edit[@"recipeId"] : @"";
    NSString* filmCode = [edit[@"filmCode"] isKindOfClass:[NSString class]] ? edit[@"filmCode"] : @"";
    int rv = edit[@"renderVersion"] ? [edit[@"renderVersion"] intValue] : 8;
    NSString* ver = [NSBundle.mainBundle objectForInfoDictionaryKey:@"CFBundleShortVersionString"] ?: @"1.3.1";

    // Non-destructive XML merge path when an existing .xmp sidecar is present
    if ([NSFileManager.defaultManager fileExistsAtPath:xp]) {
        NSString* existing = [NSString stringWithContentsOfFile:xp encoding:NSUTF8StringEncoding error:nil];
        if (existing.length) {
            NSError* parseErr = nil;
            NSXMLDocument* doc = [[NSXMLDocument alloc] initWithXMLString:existing
                                                                  options:NSXMLNodePreserveAll
                                                                    error:&parseErr];
            if (doc && !parseErr) {
                NSArray<NSXMLNode*>* descs = [doc nodesForXPath:@"//*[local-name()='Description']" error:nil];
                NSXMLElement* desc = (descs.count > 0 && [descs[0] isKindOfClass:NSXMLElement.class])
                    ? (NSXMLElement*)descs[0] : nil;
                if (desc) {
                    ensure_xml_namespace(desc, @"xmp", @"http://ns.adobe.com/xap/1.0/");
                    ensure_xml_namespace(desc, @"koma", @"https://koma.dev/ns/darkroom/1.0/");

                    // Remove conflicting child-element forms of Rating/Label before writing canonical attributes
                    NSArray<NSXMLNode*>* children = [desc.children copy];
                    for (NSXMLNode* ch in children) {
                        if (ch.kind == NSXMLElementKind &&
                            ([ch.name isEqualToString:@"xmp:Rating"] || [ch.name isEqualToString:@"xmp:Label"])) {
                            [ch detach];
                        }
                    }

                    if (![desc attributeForName:@"xmp:CreatorTool"]) {
                        set_or_replace_xml_attr(desc, @"xmp:CreatorTool", [NSString stringWithFormat:@"Koma %@", ver]);
                    }
                    set_or_replace_xml_attr(desc, @"xmp:Rating", [NSString stringWithFormat:@"%d", safeRating]);
                    set_or_replace_xml_attr(desc, @"xmp:Label", label);
                    set_or_replace_xml_attr(desc, @"koma:Favorite", favorite ? @"True" : @"False");
                    set_or_replace_xml_attr(desc, @"koma:RecipeId", recipeId);
                    set_or_replace_xml_attr(desc, @"koma:FilmCode", filmCode);
                    set_or_replace_xml_attr(desc, @"koma:RenderVersion", [NSString stringWithFormat:@"%d", rv]);

                    NSString* merged = [doc XMLStringWithOptions:NSXMLNodePrettyPrint];
                    if (merged.length) {
                        if (![merged hasSuffix:@"\n"]) merged = [merged stringByAppendingString:@"\n"];
                        NSError* err = nil;
                        BOOL ok = [merged writeToFile:xp atomically:YES encoding:NSUTF8StringEncoding error:&err];
                        if (ok && outPath) *outPath = xp;
                        return ok;
                    }
                }
            }
        }
    }

    NSMutableString* xml = [NSMutableString string];
    [xml appendString:@"<x:xmpmeta xmlns:x=\"adobe:ns:meta/\" x:xmptk=\"Koma\">\n"];
    [xml appendString:@" <rdf:RDF xmlns:rdf=\"http://www.w3.org/1999/02/22-rdf-syntax-ns#\">\n"];
    [xml appendString:@"  <rdf:Description rdf:about=\"\"\n"];
    [xml appendString:@"    xmlns:xmp=\"http://ns.adobe.com/xap/1.0/\"\n"];
    [xml appendString:@"    xmlns:koma=\"https://koma.dev/ns/darkroom/1.0/\"\n"];
    [xml appendFormat:@"    xmp:CreatorTool=\"Koma %@\"\n", xml_escape(ver)];
    [xml appendFormat:@"    xmp:Rating=\"%d\"\n", safeRating];
    if (label.length) {
        [xml appendFormat:@"    xmp:Label=\"%@\"\n", xml_escape(label)];
    }
    [xml appendFormat:@"    koma:Favorite=\"%@\"\n", favorite ? @"True" : @"False"];
    if (recipeId.length) {
        [xml appendFormat:@"    koma:RecipeId=\"%@\"\n", xml_escape(recipeId)];
    }
    if (filmCode.length) {
        [xml appendFormat:@"    koma:FilmCode=\"%@\"\n", xml_escape(filmCode)];
    }
    [xml appendFormat:@"    koma:RenderVersion=\"%d\"/>\n", rv];
    [xml appendString:@" </rdf:RDF>\n"];
    [xml appendString:@"</x:xmpmeta>\n"];

    NSError* err = nil;
    BOOL ok = [xml writeToFile:xp atomically:YES encoding:NSUTF8StringEncoding error:&err];
    if (ok && outPath) *outPath = xp;
    return ok;
}

} // namespace KomaXmpSidecar
