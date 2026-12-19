void __cdecl nReadACLData(void* tracks, void* outPosKeys, void* outRotKeys, void* outScaleKeys);
void* __cdecl nAllocate(size_t size, size_t alignment);
void __cdecl nDeallocate(void* ptr, size_t size);
// ACL reader with bind-pose defaults for stripped sub-tracks (rot/trans/scale)
void __cdecl nReadACLDataEx(void* tracks, void* outPosKeys, void* outRotKeys, void* outScaleKeys,
	const float* refPositions, const float* refRotations, const float* refScales,
	const int* trackToBone, int numBones, int numTracks);
