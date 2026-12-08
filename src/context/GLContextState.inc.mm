// This file is textually included by GLContext.mm. Do not compile it directly.
// It contains GLContext fixed-state-domain method definitions split out for navigation only.

#ifndef GL_TEXTURE_COORD_ARRAY
#define GL_TEXTURE_COORD_ARRAY 0x8078
#endif
#ifndef GL_CLAMP_VERTEX_COLOR
#define GL_CLAMP_VERTEX_COLOR 0x891A
#endif
#ifndef GL_CLAMP_FRAGMENT_COLOR
#define GL_CLAMP_FRAGMENT_COLOR 0x891B
#endif
#ifndef GL_CLAMP_READ_COLOR
#define GL_CLAMP_READ_COLOR 0x891C
#endif
#ifndef GL_FIXED_ONLY
#define GL_FIXED_ONLY 0x891D
#endif

#if defined(APPGL_GLCONTEXT_STATE_CLEAR_VIEWPORT)
void GLContext::setClearColor(GLfloat red, GLfloat green, GLfloat blue, GLfloat alpha) {
    impl_->state->setClearColor(red, green, blue, alpha);
}

void GLContext::setClearColorI(GLint red, GLint green, GLint blue, GLint alpha) {
    impl_->state->setClearColorI(red, green, blue, alpha);
}

void GLContext::setClearColorUI(GLuint red, GLuint green, GLuint blue, GLuint alpha) {
    impl_->state->setClearColorUI(red, green, blue, alpha);
}

void GLContext::setClearDepth(GLdouble depth) {
    impl_->state->setClearDepth(depth);
}

void GLContext::setClearStencil(GLint stencil) {
    impl_->state->setClearStencil(stencil);
}

void GLContext::clear(GLbitfield mask) {
    if (!recordDisplayListClear(mask)) {
        return;
    }
    if (impl_->state->isEnabled(GL_RASTERIZER_DISCARD)) {
        return;
    }
    // GL 4.6 compatibility sections 21.2 and 21.3: in selection and in
    // feedback mode "framebuffer updates ... are not performed".
    if (impl_->selection.renderMode != GL_RENDER) {
        return;
    }
    // NV_conditional_render: a false condition discards the clear.
    if (impl_->shouldSkipDrawForConditionalRender()) {
        return;
    }
    if (impl_->state->boundDrawFramebuffer() != 0) {
        if (!impl_->clearBoundFramebuffer(mask)) {
            pushError(GL_INVALID_FRAMEBUFFER_OPERATION);
        } else if ((mask & GL_DEPTH_BUFFER_BIT) != 0) {
            impl_->occlusionApproxDepthKnown = true;
            impl_->occlusionApproxDepth = static_cast<float>(
                std::clamp(impl_->state->clearState().depth, 0.0, 1.0));
        }
        return;
    }
    if ((mask & GL_COLOR_BUFFER_BIT) != 0) {
        impl_->applyDefaultFramebufferColorClear();
    }
    GLbitfield pendingBits = mask & ~GL_ACCUM_BUFFER_BIT;
    if ((mask & GL_DEPTH_BUFFER_BIT) != 0) {
        if (impl_->state->depthState().writeMask != GL_FALSE) {
            impl_->occlusionApproxDepthKnown = true;
            impl_->occlusionApproxDepth = static_cast<float>(
                std::clamp(impl_->state->clearState().depth, 0.0, 1.0));
        } else {
            pendingBits &= ~GL_DEPTH_BUFFER_BIT;
        }
    }
    const auto& clearState = impl_->state->clearState();
    if ((mask & GL_COLOR_BUFFER_BIT) != 0) {
        // A full colour clear joins the pending load-action clear; a
        // scissored or masked one is encoded in order now.
        impl_->encodeDefaultFramebufferColorClear();
        pendingBits &= ~GL_COLOR_BUFFER_BIT;
    }
    if ((pendingBits & GL_DEPTH_BUFFER_BIT) != 0) {
        GLsizei minX = 0;
        GLsizei minY = 0;
        GLsizei maxX = 0;
        GLsizei maxY = 0;
        const bool scissorActive = impl_->state->isEnabled(GL_SCISSOR_TEST);
        if (scissorActive) {
            const GLScissorState& s = impl_->state->scissor();
            if (s.width > 0 && s.height > 0) {
                maxX = std::max<GLsizei>(0, s.x + s.width);
                maxY = std::max<GLsizei>(0, s.y + s.height);
            }
        }
        impl_->ensureDefaultFramebufferDepthStencilShadowAtLeast(maxX, maxY);
        const GLfloat depthValue =
            static_cast<GLfloat>(std::clamp(clearState.depth, 0.0, 1.0));
        if (scissorActive) {
            const GLScissorState& s = impl_->state->scissor();
            minX = std::max<GLsizei>(0, s.x);
            minY = std::max<GLsizei>(0, s.y);
            maxX = std::min<GLsizei>(
                impl_->defaultFramebufferDepthStencilShadowWidth,
                s.x + s.width);
            maxY = std::min<GLsizei>(
                impl_->defaultFramebufferDepthStencilShadowHeight,
                s.y + s.height);
            for (GLsizei y = minY; y < maxY; ++y) {
                std::fill(
                    impl_->defaultFramebufferDepth32.begin() +
                        static_cast<std::size_t>(y) *
                            static_cast<std::size_t>(
                                impl_->defaultFramebufferDepthStencilShadowWidth) +
                        static_cast<std::size_t>(minX),
                    impl_->defaultFramebufferDepth32.begin() +
                        static_cast<std::size_t>(y) *
                            static_cast<std::size_t>(
                                impl_->defaultFramebufferDepthStencilShadowWidth) +
                        static_cast<std::size_t>(maxX),
                    depthValue);
            }
        } else {
            std::fill(impl_->defaultFramebufferDepth32.begin(),
                      impl_->defaultFramebufferDepth32.end(),
                      depthValue);
        }
        impl_->defaultFramebufferDepthShadowValid = true;
    }
    if ((mask & GL_STENCIL_BUFFER_BIT) != 0) {
        GLsizei requiredWidth = 0;
        GLsizei requiredHeight = 0;
        const bool scissorActive = impl_->state->isEnabled(GL_SCISSOR_TEST);
        if (scissorActive) {
            const GLScissorState& s = impl_->state->scissor();
            if (s.width > 0 && s.height > 0) {
                requiredWidth = std::max<GLsizei>(0, s.x + s.width);
                requiredHeight = std::max<GLsizei>(0, s.y + s.height);
            }
        }
        impl_->ensureDefaultFramebufferDepthStencilShadowAtLeast(
            requiredWidth, requiredHeight);
        const std::uint8_t writeMask =
            static_cast<std::uint8_t>(impl_->state->stencilState().front.writeMask & 0xFFu);
        if (writeMask != 0) {
            const std::uint8_t clearStencil =
                static_cast<std::uint8_t>(clearState.stencil & 0xFF);
            GLsizei minX = 0;
            GLsizei minY = 0;
            GLsizei maxX = impl_->defaultFramebufferDepthStencilShadowWidth;
            GLsizei maxY = impl_->defaultFramebufferDepthStencilShadowHeight;
            if (scissorActive) {
                const GLScissorState& s = impl_->state->scissor();
                minX = std::max<GLsizei>(0, s.x);
                minY = std::max<GLsizei>(0, s.y);
                maxX = std::min<GLsizei>(
                    impl_->defaultFramebufferDepthStencilShadowWidth,
                    s.x + s.width);
                maxY = std::min<GLsizei>(
                    impl_->defaultFramebufferDepthStencilShadowHeight,
                    s.y + s.height);
            }
            for (GLsizei y = minY; y < maxY; ++y) {
                for (GLsizei x = minX; x < maxX; ++x) {
                    std::uint8_t& stencil =
                        impl_->defaultFramebufferStencil8[
                            static_cast<std::size_t>(y) *
                                static_cast<std::size_t>(
                                    impl_->defaultFramebufferDepthStencilShadowWidth) +
                            static_cast<std::size_t>(x)];
                    stencil = static_cast<std::uint8_t>(
                        (stencil & ~writeMask) | (clearStencil & writeMask));
                }
            }
            impl_->defaultFramebufferStencilShadowValid = true;
        }
        if (writeMask != 0xFFu) {
            pendingBits &= ~GL_STENCIL_BUFFER_BIT;
        }
    }
    // A depth or stencil clear under the scissor test, or a stencil clear
    // whose front write mask keeps bits, writes part of the render target:
    // it is encoded now, in order, and leaves the pending clear.
    {
        const bool scissorActive = impl_->state->isEnabled(GL_SCISSOR_TEST);
        const GLuint stencilWriteMask =
            impl_->state->stencilState().front.writeMask & 0xFFu;
        const bool depthRegion =
            (pendingBits & GL_DEPTH_BUFFER_BIT) != 0 && scissorActive;
        const bool stencilRegion =
            (mask & GL_STENCIL_BUFFER_BIT) != 0 && stencilWriteMask != 0u &&
            (scissorActive || stencilWriteMask != 0xFFu);
        if ((depthRegion || stencilRegion) &&
            impl_->encodeDefaultFramebufferDepthStencilClearRegion(
                depthRegion,
                static_cast<GLfloat>(std::clamp(clearState.depth, 0.0, 1.0)),
                stencilRegion, clearState.stencil)) {
            if (depthRegion) {
                pendingBits &= ~static_cast<GLbitfield>(GL_DEPTH_BUFFER_BIT);
            }
            if (stencilRegion) {
                pendingBits &= ~static_cast<GLbitfield>(GL_STENCIL_BUFFER_BIT);
            }
        }
    }
    // Accumulate mask bits so consecutive glClear calls (e.g. color then
    // depth) don't overwrite each other before the pending clear is flushed.
    // Values are captured per bit at glClear time so a later stencil-only
    // clear cannot change an older pending depth clear value. A value is
    // taken only for a bit that stays pending: a clear encoded above as a
    // region encodes an older pending clear of the same buffer first, with
    // that clear's own value.
    if ((pendingBits & GL_DEPTH_BUFFER_BIT) != 0) {
        impl_->pendingClearDepth = clearState.depth;
    }
    if ((pendingBits & GL_STENCIL_BUFFER_BIT) != 0) {
        impl_->pendingClearStencil = clearState.stencil;
    }
    impl_->pendingMask |= pendingBits;
    impl_->pendingClear = (impl_->pendingMask & (GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT)) != 0;
}

void GLContext::setViewport(GLint x, GLint y, GLsizei width, GLsizei height) {
    // GL 4.1 §13.6.1: negative width or height raises INVALID_VALUE.
    if (width < 0 || height < 0) {
        pushError(GL_INVALID_VALUE);
        return;
    }
    impl_->viewportX = x;
    impl_->viewportY = y;
    impl_->viewportWidth = width > 0 ? width : 1;
    impl_->viewportHeight = height > 0 ? height : 1;
    impl_->state->setViewport(x, y, width, height);
    // RC-A02: ensure the drawable covers the full viewport extent.
    impl_->ensureDefaultDrawableForViewportExtent();
}

void GLContext::setScissor(GLint x, GLint y, GLsizei width, GLsizei height) {
    if (width < 0 || height < 0) {
        pushError(GL_INVALID_VALUE);
        return;
    }
    impl_->state->setScissor(x, y, width, height);
}

// GL_EXT_window_rectangles, section 17.3.X: mode is INCLUSIVE_EXT or
// EXCLUSIVE_EXT (else INVALID_ENUM), count is in [0,
// MAX_WINDOW_RECTANGLES_EXT] (else INVALID_VALUE) and no box has a negative
// width or height (else INVALID_VALUE); box i < count takes box[4i] to
// box[4i + 3] and every later box (0, 0, 0, 0) (issue 10). The command is a
// rendering state command, compiled into a display list as Scissor is
// (issue 24): the list keeps the boxes a valid call reads, and the call is
// checked when the list executes.
bool GLContext::setWindowRectangles(GLenum mode, GLsizei count, const GLint* box) {
    if (impl_->displayLists.compiling && !impl_->displayLists.replaying) {
        std::vector<GLint> captured;
        if (box != nullptr && count > 0 &&
            count <= WindowRectangles::kMaxRectangles) {
            captured.assign(box, box + static_cast<std::size_t>(count) * 4u);
        }
        if (recordDisplayListCallback([mode, count, captured](GLContext& replayContext) {
                replayContext.setWindowRectangles(
                    mode, count, captured.empty() ? nullptr : captured.data());
            })) {
            return true;
        }
    }
    if (impl_->immediate.active) {
        pushError(GL_INVALID_OPERATION, "glWindowRectanglesEXT",
                  "cannot be called inside glBegin/glEnd");
        return false;
    }
    if (mode != GL_INCLUSIVE_EXT && mode != GL_EXCLUSIVE_EXT) {
        pushError(GL_INVALID_ENUM, "glWindowRectanglesEXT",
                  "mode is not GL_INCLUSIVE_EXT or GL_EXCLUSIVE_EXT");
        return false;
    }
    if (count < 0 || count > WindowRectangles::kMaxRectangles) {
        pushError(GL_INVALID_VALUE, "glWindowRectanglesEXT",
                  "count is negative or greater than GL_MAX_WINDOW_RECTANGLES_EXT");
        return false;
    }
    if (count > 0 && box == nullptr) {
        // No boxes to read: the call leaves the state as it is.
        return true;
    }
    for (GLsizei i = 0; i < count; ++i) {
        if (box[4 * i + 2] < 0 || box[4 * i + 3] < 0) {
            pushError(GL_INVALID_VALUE, "glWindowRectanglesEXT",
                      "a window rectangle has a negative width or height");
            return false;
        }
    }
    WindowRectangles& rectangles = impl_->windowRectangles;
    rectangles.mode = mode;
    rectangles.count = count;
    for (GLint i = 0; i < WindowRectangles::kMaxRectangles; ++i) {
        auto& b = rectangles.boxes[static_cast<std::size_t>(i)];
        for (int c = 0; c < 4; ++c) {
            b[static_cast<std::size_t>(c)] = i < count ? box[4 * i + c] : 0;
        }
    }
    return true;
}

const WindowRectangles& GLContext::windowRectanglesState() const {
    return impl_->windowRectangles;
}

void GLContext::setDepthRange(GLdouble nearValue, GLdouble farValue) {
    impl_->state->setDepthRange(nearValue, farValue);
}

// GL_EXT_depth_bounds_test: DepthBoundsEXT(zmin, zmax), the extension's
// section 4.1.X. Each bound is of type clampd, clamped to [0, 1] (GL 4.6
// core table 2.2), and the check follows the conversion (section 2.2.1):
// zmin greater than zmax is INVALID_VALUE and leaves the bounds as they
// were. A rendering state command, compiled into a display list under
// construction and checked when the list executes (compatibility section
// 21.4); inside Begin and End it is INVALID_OPERATION.
bool GLContext::setDepthBounds(GLdouble zmin, GLdouble zmax) {
    if (impl_->displayLists.compiling && !impl_->displayLists.replaying &&
        recordDisplayListCallback([zmin, zmax](GLContext& replayContext) {
            replayContext.setDepthBounds(zmin, zmax);
        })) {
        return true;
    }
    if (impl_->immediate.active) {
        pushError(GL_INVALID_OPERATION, "glDepthBoundsEXT",
                  "cannot be called inside glBegin/glEnd");
        return false;
    }
    auto clampd = [](GLdouble value) {
        return value != value ? 0.0 : std::clamp(value, 0.0, 1.0);
    };
    const GLdouble lower = clampd(zmin);
    const GLdouble upper = clampd(zmax);
    if (lower > upper) {
        pushError(GL_INVALID_VALUE, "glDepthBoundsEXT",
                  "zmin is greater than zmax");
        return false;
    }
    impl_->state->setDepthBounds(lower, upper);
    return true;
}

#elif defined(APPGL_GLCONTEXT_STATE_VIEWPORT_ARRAY)
static bool viewportArraySpanSafeForDisplayListPayloadCapture(GLCapabilities* caps, GLuint first, GLsizei count) {
    if (count < 0) {
        return false;
    }
    const GLint64 maxVp = queryMaxViewports(caps);
    const GLint64 first64 = static_cast<GLint64>(first);
    if (first64 > maxVp) {
        return false;
    }
    return static_cast<GLint64>(count) <= maxVp - first64;
}

void GLContext::setViewportIndexed(GLuint index, GLfloat x, GLfloat y, GLfloat w, GLfloat h) {
    if (impl_->displayLists.compiling && !impl_->displayLists.replaying &&
        recordDisplayListCallback([index, x, y, w, h](GLContext& replayContext) {
            replayContext.setViewportIndexed(index, x, y, w, h);
        })) {
        return;
    }
    if (static_cast<GLint64>(index) >= queryMaxViewports(impl_->capabilities.get())) {
        pushError(GL_INVALID_VALUE);
        return;
    }
    if (w < 0.0f || h < 0.0f) {
        pushError(GL_INVALID_VALUE);
        return;
    }
    clampViewportArrayValues(impl_->capabilities.get(), x, y, w, h);
    impl_->state->setViewportIndexed(index, x, y, w, h);
}

void GLContext::setViewportArray(GLuint first, GLsizei count, const GLfloat* v) {
    if (impl_->displayLists.compiling && !impl_->displayLists.replaying) {
        std::vector<GLfloat> captured;
        if (viewportArraySpanSafeForDisplayListPayloadCapture(
                impl_->capabilities.get(), first, count) &&
            v != nullptr && count > 0) {
            captured.assign(v, v + static_cast<std::size_t>(count) * 4u);
        }
        if (recordDisplayListCallback([first, count, captured](GLContext& replayContext) {
                replayContext.setViewportArray(
                    first, count, captured.empty() ? nullptr : captured.data());
            })) {
            return;
        }
    }
    if (count < 0) { pushError(GL_INVALID_VALUE); return; }
    const GLint64 maxVp = queryMaxViewports(impl_->capabilities.get());
    if (static_cast<GLint64>(first) + static_cast<GLint64>(count) > maxVp) {
        pushError(GL_INVALID_VALUE);
        return;
    }
    // Per-entry negative-dimension check — reject any entry with
    // w<0 or h<0. Spec is all-or-nothing: on any invalid entry,
    // INVALID_VALUE is generated and no slot is updated.
    if (v != nullptr) {
        for (GLsizei i = 0; i < count; ++i) {
            if (v[i * 4 + 2] < 0.0f || v[i * 4 + 3] < 0.0f) {
                pushError(GL_INVALID_VALUE);
                return;
            }
        }
    }
    if (v != nullptr) {
        for (GLsizei i = 0; i < count; ++i) {
            GLfloat x = v[i * 4 + 0];
            GLfloat y = v[i * 4 + 1];
            GLfloat w = v[i * 4 + 2];
            GLfloat h = v[i * 4 + 3];
            clampViewportArrayValues(impl_->capabilities.get(), x, y, w, h);
            impl_->state->setViewportIndexed(first + static_cast<GLuint>(i), x, y, w, h);
        }
    }
}

void GLContext::setScissorIndexed(GLuint index, GLint left, GLint bottom, GLsizei width, GLsizei height) {
    if (impl_->displayLists.compiling && !impl_->displayLists.replaying &&
        recordDisplayListCallback([index, left, bottom, width, height](GLContext& replayContext) {
            replayContext.setScissorIndexed(index, left, bottom, width, height);
        })) {
        return;
    }
    if (static_cast<GLint64>(index) >= queryMaxViewports(impl_->capabilities.get())) {
        pushError(GL_INVALID_VALUE);
        return;
    }
    if (width < 0 || height < 0) {
        pushError(GL_INVALID_VALUE);
        return;
    }
    impl_->state->setScissorIndexed(index, left, bottom, width, height);
}

void GLContext::setScissorArray(GLuint first, GLsizei count, const GLint* v) {
    if (impl_->displayLists.compiling && !impl_->displayLists.replaying) {
        std::vector<GLint> captured;
        if (viewportArraySpanSafeForDisplayListPayloadCapture(
                impl_->capabilities.get(), first, count) &&
            v != nullptr && count > 0) {
            captured.assign(v, v + static_cast<std::size_t>(count) * 4u);
        }
        if (recordDisplayListCallback([first, count, captured](GLContext& replayContext) {
                replayContext.setScissorArray(
                    first, count, captured.empty() ? nullptr : captured.data());
            })) {
            return;
        }
    }
    if (count < 0) { pushError(GL_INVALID_VALUE); return; }
    const GLint64 maxVp = queryMaxViewports(impl_->capabilities.get());
    if (static_cast<GLint64>(first) + static_cast<GLint64>(count) > maxVp) {
        pushError(GL_INVALID_VALUE);
        return;
    }
    if (v != nullptr) {
        for (GLsizei i = 0; i < count; ++i) {
            if (v[i * 4 + 2] < 0 || v[i * 4 + 3] < 0) {
                pushError(GL_INVALID_VALUE);
                return;
            }
        }
    }
    impl_->state->setScissorArray(first, count, v);
}

void GLContext::setDepthRangeIndexed(GLuint index, GLdouble nearVal, GLdouble farVal) {
    if (impl_->displayLists.compiling && !impl_->displayLists.replaying &&
        recordDisplayListCallback([index, nearVal, farVal](GLContext& replayContext) {
            replayContext.setDepthRangeIndexed(index, nearVal, farVal);
        })) {
        return;
    }
    if (static_cast<GLint64>(index) >= queryMaxViewports(impl_->capabilities.get())) {
        pushError(GL_INVALID_VALUE);
        return;
    }
    impl_->state->setDepthRangeIndexed(index, nearVal, farVal);
}

void GLContext::setDepthRangeArray(GLuint first, GLsizei count, const GLdouble* v) {
    if (impl_->displayLists.compiling && !impl_->displayLists.replaying) {
        std::vector<GLdouble> captured;
        if (viewportArraySpanSafeForDisplayListPayloadCapture(
                impl_->capabilities.get(), first, count) &&
            v != nullptr && count > 0) {
            captured.assign(v, v + static_cast<std::size_t>(count) * 2u);
        }
        if (recordDisplayListCallback([first, count, captured](GLContext& replayContext) {
                replayContext.setDepthRangeArray(
                    first, count, captured.empty() ? nullptr : captured.data());
            })) {
            return;
        }
    }
    if (count < 0) { pushError(GL_INVALID_VALUE); return; }
    const GLint64 maxVp = queryMaxViewports(impl_->capabilities.get());
    if (static_cast<GLint64>(first) + static_cast<GLint64>(count) > maxVp) {
        pushError(GL_INVALID_VALUE);
        return;
    }
    impl_->state->setDepthRangeArray(first, count, v);
}

// GL_NV_viewport_swizzle, section 13.X: ViewportSwizzleNV sets the x, y, z
// and w swizzle of viewport `index`. An index of MAX_VIEWPORTS or more is
// INVALID_VALUE, and a value that is not one of
// VIEWPORT_SWIZZLE_{POSITIVE,NEGATIVE}_{X,Y,Z,W}_NV is INVALID_ENUM (the
// extension's Errors); an erroneous call changes nothing. The command is a
// state command that a display list under construction keeps, as
// ViewportIndexedf is, the call being checked when the list executes.
bool GLContext::setViewportSwizzle(GLuint index, GLenum swizzlex, GLenum swizzley,
                                   GLenum swizzlez, GLenum swizzlew) {
    if (impl_->displayLists.compiling && !impl_->displayLists.replaying &&
        recordDisplayListCallback(
            [index, swizzlex, swizzley, swizzlez, swizzlew](GLContext& replayContext) {
                replayContext.setViewportSwizzle(index, swizzlex, swizzley,
                                                 swizzlez, swizzlew);
            })) {
        return true;
    }
    // MAX_VIEWPORTS is 16, the viewports the state holds.
    if (static_cast<GLint64>(index) >=
            std::min<GLint64>(queryMaxViewports(impl_->capabilities.get()),
                              static_cast<GLint64>(ViewportSwizzle::kViewports))) {
        pushError(GL_INVALID_VALUE, "glViewportSwizzleNV",
                  "index is not less than GL_MAX_VIEWPORTS");
        return false;
    }
    const GLenum values[4] = {swizzlex, swizzley, swizzlez, swizzlew};
    for (const GLenum value : values) {
        if (value < GL_VIEWPORT_SWIZZLE_POSITIVE_X_NV ||
            value > GL_VIEWPORT_SWIZZLE_NEGATIVE_W_NV) {
            pushError(GL_INVALID_ENUM, "glViewportSwizzleNV",
                      "a swizzle is not a GL_VIEWPORT_SWIZZLE_* value");
            return false;
        }
    }
    auto& codes = impl_->viewportSwizzle.codes[index];
    for (std::size_t c = 0; c < 4; ++c) {
        codes[c] = static_cast<std::uint8_t>(values[c] -
                                             GL_VIEWPORT_SWIZZLE_POSITIVE_X_NV);
    }
    return true;
}

const ViewportSwizzle& GLContext::viewportSwizzleState() const {
    return impl_->viewportSwizzle;
}

ViewportSwizzle GLContext::viewportSwizzleForDraw() const {
    return impl_->viewportSwizzleAppliedOnCpu ? ViewportSwizzle{}
                                              : impl_->viewportSwizzle;
}

#elif defined(APPGL_GLCONTEXT_STATE_TESSELLATION_PATCH)
// The patch parameters are display-list state: a list being compiled
// records them and applies them on replay, so a draw recorded after them
// tessellates with the recorded values rather than whatever is current
// when the list is called.
void GLContext::setPatchParameteri(GLenum pname, GLint value) {
    if (impl_->displayLists.compiling && !impl_->displayLists.replaying) {
        Impl::DisplayListCommand command;
        command.kind = Impl::DisplayListCommand::Kind::Callback;
        command.callback = [pname, value](GLContext& context) {
            context.impl_->state->setPatchParameteri(pname, value);
        };
        impl_->displayLists.compileCommands.push_back(std::move(command));
        if (!impl_->displayLists.compileAndExecute) {
            return;
        }
    }
    impl_->state->setPatchParameteri(pname, value);
}

void GLContext::setPatchParameterfv(GLenum pname, const GLfloat* values) {
    if (impl_->displayLists.compiling && !impl_->displayLists.replaying) {
        const std::size_t count = (pname == GL_PATCH_DEFAULT_INNER_LEVEL) ? 2u : 4u;
        std::array<GLfloat, 4> copy{0.0f, 0.0f, 0.0f, 0.0f};
        for (std::size_t i = 0; i < count; ++i) {
            copy[i] = values[i];
        }
        Impl::DisplayListCommand command;
        command.kind = Impl::DisplayListCommand::Kind::Callback;
        command.callback = [pname, copy](GLContext& context) {
            context.impl_->state->setPatchParameterfv(pname, copy.data());
        };
        impl_->displayLists.compileCommands.push_back(std::move(command));
        if (!impl_->displayLists.compileAndExecute) {
            return;
        }
    }
    impl_->state->setPatchParameterfv(pname, values);
}

#elif defined(APPGL_GLCONTEXT_STATE_FIXED_FUNCTION)
void GLContext::setBlendFuncSeparate(GLenum srcRGB, GLenum dstRGB, GLenum srcAlpha, GLenum dstAlpha) {
    impl_->state->setBlendFuncSeparate(srcRGB, dstRGB, srcAlpha, dstAlpha);
}

void GLContext::setBlendFuncSeparatei(GLuint index, GLenum srcRGB, GLenum dstRGB, GLenum srcAlpha, GLenum dstAlpha) {
    impl_->state->setBlendFuncSeparatei(index, srcRGB, dstRGB, srcAlpha, dstAlpha);
}

void GLContext::setBlendEquationSeparate(GLenum equationRGB, GLenum equationAlpha) {
    impl_->state->setBlendEquationSeparate(equationRGB, equationAlpha);
}

void GLContext::setBlendEquationSeparatei(GLuint index, GLenum equationRGB, GLenum equationAlpha) {
    impl_->state->setBlendEquationSeparatei(index, equationRGB, equationAlpha);
}

void GLContext::setBlendColor(GLfloat red, GLfloat green, GLfloat blue, GLfloat alpha) {
    impl_->state->setBlendColor(red, green, blue, alpha);
}

void GLContext::setColorMask(GLboolean red, GLboolean green, GLboolean blue, GLboolean alpha) {
    impl_->state->setColorMask(red, green, blue, alpha);
}

void GLContext::setColorMaski(GLuint index, GLboolean red, GLboolean green, GLboolean blue, GLboolean alpha) {
    impl_->state->setColorMaski(index, red, green, blue, alpha);
}

void GLContext::setMinSampleShading(GLfloat value) {
    impl_->state->setMinSampleShading(value);
}

// GL_NV_alpha_to_coverage_dither_control: mode is
// ALPHA_TO_COVERAGE_DITHER_DEFAULT_NV, ALPHA_TO_COVERAGE_DITHER_ENABLE_NV or
// ALPHA_TO_COVERAGE_DITHER_DISABLE_NV, else INVALID_ENUM (GL 4.6 core section
// 2.3.1). The command is a rendering state command, compiled into a display
// list as PolygonOffset is (the compatibility profile's section 21.4.1 does not
// name it among the commands a list executes at once); the call is checked
// when the list executes.
bool GLContext::setAlphaToCoverageDitherControl(GLenum mode) {
    if (recordDisplayListCallback([mode](GLContext& replayContext) {
            replayContext.setAlphaToCoverageDitherControl(mode);
        })) {
        return true;
    }
    if (impl_->immediate.active) {
        pushError(GL_INVALID_OPERATION, "glAlphaToCoverageDitherControlNV",
                  "cannot be called inside glBegin/glEnd");
        return false;
    }
    if (mode != GL_ALPHA_TO_COVERAGE_DITHER_DEFAULT_NV &&
        mode != GL_ALPHA_TO_COVERAGE_DITHER_ENABLE_NV &&
        mode != GL_ALPHA_TO_COVERAGE_DITHER_DISABLE_NV) {
        pushError(GL_INVALID_ENUM, "glAlphaToCoverageDitherControlNV",
                  "mode is not a dither mode of alpha to coverage");
        return false;
    }
    impl_->state->setAlphaToCoverageDitherMode(mode);
    return true;
}

void GLContext::setDepthFunc(GLenum func) {
    impl_->state->setDepthFunc(func);
}

void GLContext::setDepthMask(GLboolean flag) {
    impl_->state->setDepthMask(flag);
}

void GLContext::setStencilFuncSeparate(GLenum face, GLenum func, GLint ref, GLuint mask) {
    impl_->state->setStencilFuncSeparate(face, func, ref, mask);
}

void GLContext::setStencilOpSeparate(GLenum face, GLenum fail, GLenum depthFail, GLenum depthPass) {
    impl_->state->setStencilOpSeparate(face, fail, depthFail, depthPass);
}

void GLContext::setStencilMaskSeparate(GLenum face, GLuint mask) {
    impl_->state->setStencilMaskSeparate(face, mask);
}

void GLContext::setCullFace(GLenum mode) {
    impl_->state->setCullFace(mode);
}

void GLContext::setFrontFace(GLenum mode) {
    impl_->state->setFrontFace(mode);
}

void GLContext::setPolygonMode(GLenum face, GLenum mode) {
    // GL 4.6 compatibility section 14.6.4: face is FRONT, BACK or
    // FRONT_AND_BACK and mode POINT, LINE or FILL; any other value generates
    // INVALID_ENUM and leaves the state unchanged. GL_NV_fill_rectangle adds
    // the mode FILL_RECTANGLE_NV, a mode only while its name is advertised.
    if (face != GL_FRONT && face != GL_BACK && face != GL_FRONT_AND_BACK) {
        pushError(GL_INVALID_ENUM);
        return;
    }
    const bool modeValid =
        mode == GL_POINT || mode == GL_LINE || mode == GL_FILL ||
        (mode == GL_FILL_RECTANGLE_NV &&
         extensions::nvFillRectangleRequested());
    if (!modeValid) {
        pushError(GL_INVALID_ENUM);
        return;
    }
    impl_->state->setPolygonMode(face, mode);
}

void GLContext::setPolygonOffset(GLfloat factor, GLfloat units) {
    // PolygonOffset and PolygonOffsetClamp are placed in a display list
    // under construction (the compatibility profile's section 21.4.1 does
    // not name them among the commands a list executes at once): a draw
    // the list replays after them is offset by the values the list holds.
    if (recordDisplayListCallback([factor, units](GLContext& replayContext) {
            replayContext.setPolygonOffset(factor, units);
        })) {
        return;
    }
    impl_->state->setPolygonOffset(factor, units);
}

void GLContext::setLineWidth(GLfloat width) {
    impl_->state->setLineWidth(width);
}

void GLContext::setPointSize(GLfloat size) {
    impl_->state->setPointSize(size);
}

bool GLContext::setPointSpriteCoordOrigin(GLenum origin) {
    if (origin != GL_UPPER_LEFT && origin != GL_LOWER_LEFT) {
        pushError(GL_INVALID_VALUE);
        return false;
    }
    impl_->state->setPointSpriteCoordOrigin(origin);
    return true;
}

bool GLContext::provokingVertex(GLenum mode) {
    if (mode != GL_FIRST_VERTEX_CONVENTION &&
        mode != GL_LAST_VERTEX_CONVENTION) {
        pushError(GL_INVALID_ENUM);
        return false;
    }
    impl_->state->setProvokingVertexMode(mode);
    return true;
}

void GLContext::setHint(GLenum target, GLenum mode) {
    impl_->state->setHint(target, mode);
}

bool GLContext::setAlphaFuncCompat(GLenum func, GLfloat ref) {
    if (impl_->displayLists.compiling && !impl_->displayLists.replaying) {
        Impl::DisplayListCommand command;
        command.kind = Impl::DisplayListCommand::Kind::AlphaFunc;
        command.enumValue = func;
        command.values[0] = ref;
        impl_->displayLists.compileCommands.push_back(command);
        if (!impl_->displayLists.compileAndExecute) {
            return true;
        }
    }
    impl_->state->setAlphaFunc(func, ref);
    return true;
}

#elif defined(APPGL_GLCONTEXT_STATE_ENABLE)
void GLContext::setEnabled(GLenum cap, bool enabled) {
    if (impl_->displayLists.compiling && !impl_->displayLists.replaying) {
        Impl::DisplayListCommand command;
        command.kind = Impl::DisplayListCommand::Kind::Enable;
        command.enumValue = cap;
        command.values[0] = enabled ? 1.0f : 0.0f;
        impl_->displayLists.compileCommands.push_back(command);
        if (!impl_->displayLists.compileAndExecute) {
            return;
        }
    }
    if (enabled) {
        impl_->state->enable(cap);
    } else {
        impl_->state->disable(cap);
    }
}

bool GLContext::isEnabled(GLenum cap) const {
    if (cap == GL_TEXTURE_COORD_ARRAY) {
        return isLegacyClientArrayEnabled(GL_TEXTURE_COORD_ARRAY);
    }
    return impl_->state->isEnabled(cap);
}

bool GLContext::clampColor(GLenum target, GLenum clamp) {
    if (clamp != GL_TRUE && clamp != GL_FALSE && clamp != GL_FIXED_ONLY) {
        pushError(GL_INVALID_ENUM, "glClampColor", "invalid clamp mode");
        return false;
    }
    switch (target) {
        case GL_CLAMP_VERTEX_COLOR:
            impl_->clampVertexColorMode = clamp;
            return true;
        case GL_CLAMP_FRAGMENT_COLOR:
            impl_->clampFragmentColorMode = clamp;
            return true;
        case GL_CLAMP_READ_COLOR:
            impl_->clampReadColorMode = clamp;
            return true;
        default:
            pushError(GL_INVALID_ENUM, "glClampColor", "invalid target");
            return false;
    }
}

#elif defined(APPGL_GLCONTEXT_STATE_CLIP_CONTROL)
bool GLContext::clipControl(GLenum origin, GLenum depth) {
    if (origin != GL_LOWER_LEFT && origin != GL_UPPER_LEFT) {
        pushError(GL_INVALID_ENUM);
        return false;
    }
    if (depth != GL_NEGATIVE_ONE_TO_ONE && depth != GL_ZERO_TO_ONE) {
        pushError(GL_INVALID_ENUM);
        return false;
    }
    impl_->state->setClipOrigin(origin);
    impl_->state->setClipDepthMode(depth);
    return true;
}

#elif defined(APPGL_GLCONTEXT_STATE_POLYGON_OFFSET_CLAMP)
bool GLContext::polygonOffsetClamp(GLfloat factor, GLfloat units, GLfloat clamp) {
    // Placed in a display list under construction, as PolygonOffset is.
    if (recordDisplayListCallback([factor, units, clamp](GLContext& replayContext) {
            (void)replayContext.polygonOffsetClamp(factor, units, clamp);
        })) {
        return true;
    }
    // Extends glPolygonOffset with a clamp value. Store factor/units/clamp via
    // the state tracker for Metal's setDepthBias:slopeScale:clamp:.
    impl_->state->setPolygonOffsetClamp(factor, units, clamp);
    return true;
}

#else
#error "GLContextState.inc.mm included without a state section selector"
#endif
