/* C17 6.10.9 EXAMPLE: _Pragma made by a macro */
#define LISTING(x) PRAGMA(listing on #x)
#define PRAGMA(x) _Pragma(#x)
LISTING ( ..\listing.dir )
