/*
 * Copyright (c) 2026 Sapporo_ningyo
 *
 * Licensed under Apache License 2.0; see LICENSE and NOTICE.
 */

#pragma once

struct ID3D11Device;
struct ID3D11DeviceContext;

bool create_headless_d3d_device(ID3D11Device*& device, ID3D11DeviceContext*& context,
                                const char*& driver);

class ScopedComApartment {
public:
    ScopedComApartment();
    ~ScopedComApartment();
    ScopedComApartment(const ScopedComApartment&) = delete;
    ScopedComApartment& operator=(const ScopedComApartment&) = delete;

    bool ready() const;

private:
    long result_;
};
