/*
 * Copyright (c) 2026, Oracle and/or its affiliates. All rights reserved.
 * DO NOT ALTER OR REMOVE COPYRIGHT NOTICES OR THIS FILE HEADER.
 *
 * This code is free software; you can redistribute it and/or modify it
 * under the terms of the GNU General Public License version 2 only, as
 * published by the Free Software Foundation.  Oracle designates this
 * particular file as subject to the "Classpath" exception as provided
 * by Oracle in the LICENSE file that accompanied this code.
 *
 * This code is distributed in the hope that it will be useful, but WITHOUT
 * ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or
 * FITNESS FOR A PARTICULAR PURPOSE.  See the GNU General Public License
 * version 2 for more details (a copy is included in the LICENSE file that
 * accompanied this code).
 *
 * You should have received a copy of the GNU General Public License version
 * 2 along with this work; if not, write to the Free Software Foundation,
 * Inc., 51 Franklin St, Fifth Floor, Boston, MA 02110-1301 USA.
 *
 * Please contact Oracle, 500 Oracle Parkway, Redwood Shores, CA 94065 USA
 * or visit www.oracle.com if you need additional information or have any
 * questions.
 */

#include "oops/typeArrayOop.inline.hpp"
#include "services/memoryPool.hpp"
#include "services/memoryService.hpp"
#include "services/memoryUsage.hpp"
#include "svmGlobalData.hpp"
#include "svmMetaspace.hpp"
#include "utilities/debug.hpp"
#include "utilities/globalDefinitions.hpp"


namespace svm_gc {

// The closed or open image heap regions. Image heap objects are never collected or moved, so
// all values are constant.
class SVMImageHeapPool : public MemoryPool {
 private:
  size_t _used;

 public:
  SVMImageHeapPool(const char* name, size_t used, size_t size) :
    MemoryPool(name, MemoryPool::NonHeap, size, size, false /* support_usage_threshold */, false /* support_gc_threshold */),
    _used(used) {
    assert(used <= size, "must be");
  }

  MemoryUsage get_memory_usage() override {
    return MemoryUsage(initial_size(), _used, initial_size(), max_size());
  }

  size_t used_in_bytes() override {
    return _used;
  }
};

// The metaspace regions, which are committed on demand. Metaspace objects are never collected or
// moved.
class SVMMetaspacePool : public MemoryPool {
 public:
  SVMMetaspacePool() :
    MemoryPool("metaspace", MemoryPool::NonHeap, 0, SVMGlobalData::_metaspace_size,
               false /* support_usage_threshold */, false /* support_gc_threshold */) {}

  MemoryUsage get_memory_usage() override {
    SVMMetaspace* metaspace = SVMMetaspace::metaspace();
    size_t used = metaspace->used_bytes();
    // The values are updated independently, so make them consistent under races.
    size_t committed = MAX2(used, metaspace->committed_bytes());
    return MemoryUsage(initial_size(), used, committed, max_size());
  }

  size_t used_in_bytes() override {
    return SVMMetaspace::metaspace()->used_bytes();
  }
};

static size_t image_heap_used_bytes(int first_region, int region_count, size_t region_size) {
  typeArrayOop free_spaces = SVMIsolateData::_image_heap_region_free_spaces;
  size_t used = 0;
  for (int i = first_region; i < first_region + region_count; i++) {
    size_t free = (size_t)free_spaces->int_at(i);
    assert(free <= region_size, "must be");
    used += region_size - free;
  }
  return used;
}

// HotSpot adds the code heap and metaspace pools here. SVM has neither of them, but it adds the
// pools of the image heap and the metaspace regions at the start of the heap instead. Like in
// HotSpot, these pools must be added before the heap pools (see MemoryService::set_universe_heap()),
// so they come first in the pool list and the GC statistics cover them.
void MemoryService::add_svm_memory_pools() {
  int closed_regions = SVMGlobalData::_closed_image_heap_regions;
  int open_regions = SVMGlobalData::_open_image_heap_regions;
  assert(closed_regions >= 0 && open_regions >= 0 && closed_regions + open_regions > 0, "image heap must be initialized");
  // The free space array can be slightly larger than the number of image heap regions.
  assert(SVMIsolateData::_image_heap_region_free_spaces->length() >= closed_regions + open_regions, "must be");
  assert(SVMGlobalData::_image_heap_size % (size_t)(closed_regions + open_regions) == 0, "image heap must consist of whole regions");
  size_t region_size = SVMGlobalData::_image_heap_size / (size_t)(closed_regions + open_regions);

  _pools_list->append(new SVMImageHeapPool("image heap (closed)", image_heap_used_bytes(0, closed_regions, region_size),
                                           (size_t)closed_regions * region_size));
  _pools_list->append(new SVMImageHeapPool("image heap (open)", image_heap_used_bytes(closed_regions, open_regions, region_size),
                                           (size_t)open_regions * region_size));
  if (SVMGlobalData::_metaspace_size > 0) {
    _pools_list->append(new SVMMetaspacePool());
  }
}

} // namespace svm_gc
