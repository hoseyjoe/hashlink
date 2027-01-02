/*
	The file dialogs on macOS (NSOpenPanel and NSSavePanel). The rest of the
	library is ui_stub.c there, which leaves these two functions out.
*/
#define HL_NAME(n) ui_##n
#include <hl.h>
#include <unistd.h>
#include <AppKit/AppKit.h>
#include <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

static NSString *get_string( vdynamic *options, const char *field ) {
	const uchar *str = (const uchar*)hl_dyn_getp(options,hl_hash_utf8(field),&hlt_bytes);
	return str ? [NSString stringWithCharacters:(const unichar*)str length:ustrlen(str)] : nil;
}

/*
	The types of one filter ("*.png;*.jpg"), or nil when it lets every file through.
*/
static NSArray<UTType*> *filter_types( const uchar *pattern ) {
	NSMutableArray<UTType*> *types = [NSMutableArray array];
	NSString *str = [NSString stringWithCharacters:(const unichar*)pattern length:ustrlen(pattern)];
	for( NSString *p in [str componentsSeparatedByString:@";"] ) {
		NSString *ext = [p pathExtension];
		// made up on the spot for an extension no application has declared
		UTType *type = [ext length] == 0 || [ext isEqualToString:@"*"] ? nil : [UTType typeWithFilenameExtension:ext];
		if( type == nil )
			return nil;
		[types addObject:type];
	}
	return types;
}

/*
	The types the panel accepts, empty for all of them. It has no list to pick a
	filter from, as the Windows dialog does: opening takes the files of any filter,
	and saving, where the type is also the extension given to the file, takes the
	filter asked for.
*/
static NSArray<UTType*> *allowed_types( bool forSave, vdynamic *options ) {
	NSMutableArray<UTType*> *all = [NSMutableArray array];
	varray *filters = (varray*)hl_dyn_getp(options,hl_hash_utf8("filters"),&hlt_array);
	int index = hl_dyn_geti(options,hl_hash_utf8("filterIndex"),&hlt_i32);
	int i;
	if( !filters )
		return all;
	for(i=0;i<filters->size/2;i++) {
		if( forSave && i != index )
			continue;
		NSArray<UTType*> *types = filter_types(hl_aptr(filters,const uchar*)[i * 2 + 1]);
		if( types == nil )
			return [NSArray array];
		[all addObjectsFromArray:types];
	}
	return all;
}

/*
	Shows the panel until the user answers. Main thread only. The path is the
	caller's to free, NULL when the user cancels.
*/
static unichar *run_panel( bool forSave, bool isFolder, NSString *title, NSString *directory, NSString *fileName, NSArray<UTType*> *types ) {
	NSApplication *app = [NSApplication sharedApplication];
	NSWindow *previous = [app keyWindow];
	NSSavePanel *panel = forSave ? [NSSavePanel savePanel] : [NSOpenPanel openPanel];
	unichar *result = NULL;

	// a program with no window of its own is not allowed to show one until it says so
	if( [app activationPolicy] == NSApplicationActivationPolicyProhibited )
		[app setActivationPolicy:NSApplicationActivationPolicyAccessory];
	if( ![app isActive] )
		[app activateIgnoringOtherApps:YES];

	if( title ) {
		[panel setTitle:title];
		// an open panel does not show its title
		if( !forSave ) [panel setMessage:title];
	}
	if( directory )
		[panel setDirectoryURL:[NSURL fileURLWithPath:directory isDirectory:YES]];
	if( isFolder ) {
		[(NSOpenPanel*)panel setCanChooseFiles:NO];
		[(NSOpenPanel*)panel setCanChooseDirectories:YES];
		[panel setCanCreateDirectories:YES];
	} else
		[panel setAllowedContentTypes:types];
	if( forSave && fileName )
		[panel setNameFieldStringValue:fileName];

	if( [panel runModal] == NSModalResponseOK ) {
		NSString *path = [[panel URL] path];
		// a URL has its accents as separate characters, which few programs draw well. Mac disks
		// take either form, but a network one may not: keep it if only that one is there.
		NSString *composed = [path precomposedStringWithCanonicalMapping];
		if( access([composed UTF8String], F_OK) == 0 || access([path UTF8String], F_OK) != 0 )
			path = composed;
		NSUInteger len = [path length];
		result = (unichar*)calloc(len + 1, sizeof(unichar));
		[path getCharacters:result range:NSMakeRange(0, len)];
	}
	[panel orderOut:nil];
	[previous makeKeyAndOrderFront:nil];
	return result;
}

static vbyte *choose( bool forSave, bool isFolder, vdynamic *options ) {
	unichar *path = NULL;
	vbyte *result = NULL;
	@autoreleasepool {
		NSString *title = get_string(options, "title");
		NSString *directory = get_string(options, "directory");
		NSString *fileName = get_string(options, "fileName");
		NSArray<UTType*> *types = isFolder ? nil : allowed_types(forSave, options);
		// the GC must not wait for the dialog
		hl_blocking(true);
		if( [NSThread isMainThread] )
			path = run_panel(forSave, isFolder, title, directory, fileName, types);
		else {
			// AppKit wants the main thread, which has to be handling events for this to run
			__block unichar *out = NULL;
			dispatch_sync(dispatch_get_main_queue(), ^{
				hl_blocking(true);
				out = run_panel(forSave, isFolder, title, directory, fileName, types);
				hl_blocking(false);
			});
			path = out;
		}
		hl_blocking(false);
	}
	if( path ) {
		result = hl_copy_bytes((vbyte*)path, (int)(ustrlen((uchar*)path) + 1) * 2);
		free(path);
	}
	return result;
}

HL_PRIM vbyte *HL_NAME(ui_choose_file)( bool forSave, vdynamic *options ) {
	bool isFolder = !forSave && hl_dyn_geti(options,hl_hash_utf8("isFolder"),&hlt_bool);
	return choose(forSave, isFolder, options);
}

HL_PRIM vbyte *HL_NAME(ui_choose_dir)( vdynamic *options ) {
	return choose(false, true, options);
}

/*
	Only here to be found: a ui.hdll from before these dialogs has the two
	functions above as well, and answers as if the user had cancelled. Bound as
	an optional primitive ("?ui"), this one tells them apart.
*/
HL_PRIM bool HL_NAME(ui_has_file_dialogs)() {
	return true;
}

DEFINE_PRIM(_BOOL, ui_has_file_dialogs, _NO_ARG);
DEFINE_PRIM(_BYTES, ui_choose_file, _BOOL _DYN);
DEFINE_PRIM(_BYTES, ui_choose_dir, _DYN);
